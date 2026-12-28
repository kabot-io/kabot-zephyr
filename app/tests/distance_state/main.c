#include "distance_sample.h"
#include "motor_sample.h"
#include "zbus/channels/state_channel.h"
#include "zbus/state/state_aggregator.h"
#include <zephyr/ztest.h>

static int fetch_result, range_status, distance_mm;

static int fake_fetch(const struct device *dev, enum sensor_channel channel)
{
	return fetch_result;
}

static int fake_get(const struct device *dev, enum sensor_channel channel, struct sensor_value *value)
{
	if (channel == (enum sensor_channel)SENSOR_CHAN_VL53L0X_RANGE_STATUS) {
		value->val1 = range_status;
		return 0;
	}
	if (channel != SENSOR_CHAN_DISTANCE || distance_mm < 0) {
		return -EINVAL;
	}
	return sensor_value_from_milli(value, distance_mm);
}

static DEVICE_API(sensor, fake_api) = {.sample_fetch = fake_fetch, .channel_get = fake_get};
DEVICE_DEFINE(fake_tof, "fake_tof", NULL, NULL, NULL, NULL, POST_KERNEL, 90, &fake_api);

ZTEST(distance_state, test_validity_and_cap)
{
	const struct device *dev = DEVICE_GET(fake_tof);
	StateScalar sample = StateScalar_init_zero;

	distance_mm = 1250;
	zassert_true(read_distance(dev, "tof_left", &sample));
	zassert_equal(sample.state, 1.25f);
	distance_mm = 2300;
	zassert_true(read_distance(dev, "tof_left", &sample));
	zassert_equal(sample.state, 2.0f);
	sample.header.stamp = 12345;
	range_status = 4;
	zassert_false(read_distance(dev, "tof_left", &sample));
	range_status = 0;
	distance_mm = -1;
	zassert_false(read_distance(dev, "tof_left", &sample));
	distance_mm = 500;
	fetch_result = -EIO;
	zassert_false(read_distance(dev, "tof_left", &sample));
	fetch_result = 0;
	zassert_equal(sample.header.stamp, 12345);
	zassert_equal(sample.state, 2.0f);
}

ZTEST(distance_state, test_independent_updates)
{
	State update = State_init_zero;
	State snapshot;

	update.has_distance_left = true;
	update.distance_left.has_header = true;
	update.distance_left.header.stamp = 101;
	update.distance_left.state = 0.25f;
	zassert_ok(publish_state_msg(&update, K_NO_WAIT));
	update.distance_left.header.stamp = 90;
	update.distance_left.state = 1.0f;
	update.has_distance_center = true;
	update.distance_center.has_header = true;
	update.distance_center.header.stamp = 112;
	update.distance_center.state = 1.5f;
	zassert_ok(publish_state_msg(&update, K_NO_WAIT));
	update.has_distance_left = false;
	update.has_distance_center = false;
	update.has_distance_right = true;
	update.distance_right.has_header = true;
	update.distance_right.header.stamp = 123;
	update.distance_right.state = 2.0f;
	zassert_ok(publish_state_msg(&update, K_NO_WAIT));
	state_aggregator_get_snapshot(&snapshot);
	zassert_true(snapshot.has_distance_left && snapshot.has_distance_center &&
		     snapshot.has_distance_right);
	zassert_equal(snapshot.distance_left.header.stamp, 101);
	zassert_equal(snapshot.distance_left.state, 0.25f);
	zassert_equal(snapshot.distance_center.state, 1.5f);
	zassert_equal(snapshot.distance_right.state, 2.0f);

	uint8_t packet[128];
	pb_ostream_t stream = pb_ostream_from_buffer(packet, sizeof(packet));
	zassert_true(pb_encode(&stream, State_fields, &snapshot));
	printk("Distance packet: ");
	for (size_t index = 0; index < stream.bytes_written; index++) {
		printk("%02x", packet[index]);
	}
	printk("\n");
}

ZTEST(motor_state, test_paired_counts)
{
	struct motor_tracker tracker = {0};
	State update = State_init_zero;
	State snapshot;
	const float scale[] = {6.2831853f / 4172, 6.2831853f / 4172};
	int32_t counts[] = {INT32_MAX, INT32_MIN};

	zassert_true(motor_sample(&tracker, counts, scale, 0, 40, 40, "motors", &update));
	zassert_true(update.has_motor_position && !update.has_motor_velocity);
	zassert_equal(update.motor_position.state.x, 0);
	counts[0] = INT32_MIN + 8343;
	counts[1] = INT32_MAX - 2085;
	zassert_true(motor_sample(&tracker, counts, scale, 50000000, 40, 40, "motors", &update));
	zassert_true(update.has_motor_velocity && update.motor_velocity.has_state);
	zassert_within(update.motor_position.state.x, 12.56637f, 0.001f);
	zassert_within(update.motor_position.state.y, -3.14159f, 0.001f);
	zassert_within(update.motor_velocity.state.x, 251.327f, 0.001f);
	zassert_within(update.motor_velocity.state.y, -62.832f, 0.001f);
	zassert_ok(publish_state_msg(&update, K_NO_WAIT));
	zassert_false(motor_sample(&tracker, counts, scale, 50000000, 40, 40, "motors", &update));
	counts[0] -= 4172;
	zassert_true(motor_sample(&tracker, counts, scale, 250000000, 40, 40, "motors", &update));
	zassert_false(update.has_motor_velocity);
	zassert_ok(publish_state_msg(&update, K_NO_WAIT));
	state_aggregator_get_snapshot(&snapshot);
	zassert_within(snapshot.motor_position.state.x, 6.283185f, 0.001f);
	zassert_equal(snapshot.motor_position.header.stamp, 250);
	zassert_equal(snapshot.motor_velocity.header.stamp, 50);
	zassert_true(motor_sample(&tracker, counts, scale, 290000000, 40, 40, "motors", &update));
	zassert_true(update.has_motor_velocity);
	zassert_equal(update.motor_velocity.state.x, 0);
	zassert_equal(update.motor_velocity.state.y, 0);
}

ZTEST(motor_state, test_rolling_velocity)
{
	struct motor_tracker tracker = {0};
	State update = State_init_zero;
	const float scale[] = {1.0f, 1.0f};
	int32_t counts[] = {0, 0};

	for (int step = 0; step <= 50; step++) {
		counts[0] = step / 4;
		counts[1] = -counts[0];
		zassert_true(motor_sample(&tracker, counts, scale, step * 10000000ULL,
					 10, 40, "motors", &update));
		zassert_equal(update.motor_position.state.x, counts[0]);
		if (step >= 4) {
			zassert_equal(update.motor_velocity.header.stamp, step * 10);
			zassert_within(update.motor_velocity.state.x, 25.0f, 0.001f);
			zassert_within(update.motor_velocity.state.y, -25.0f, 0.001f);
		}
	}
	zassert_true(motor_sample(&tracker, counts, scale, 511000000, 10, 40, "motors", &update));
	zassert_within(update.motor_velocity.state.x, 1000.0f / 41, 0.001f);
	zassert_true(motor_sample(&tracker, counts, scale, 521000000, 10, 10, "motors", &update));
	zassert_equal(update.motor_velocity.state.x, 0);
	zassert_true(motor_sample(&tracker, counts, scale, 560000000, 10, 40, "motors", &update));
	zassert_false(update.has_motor_velocity);
	counts[0]++;
	zassert_true(motor_sample(&tracker, counts, scale, 570000000, 10, 40, "motors", &update));
	zassert_within(update.motor_velocity.state.x, 100.0f, 0.001f);
}

ZTEST_SUITE(motor_state, NULL, NULL, NULL, NULL, NULL);
ZTEST_SUITE(distance_state, NULL, NULL, NULL, NULL, NULL);