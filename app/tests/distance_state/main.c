#include "distance_sample.h"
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

ZTEST_SUITE(distance_state, NULL, NULL, NULL, NULL, NULL);