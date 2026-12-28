#include "zbus/state/encoder_publisher.h"
#include "motor_sample.h"

#include "zbus/channels/sensor_channel.h"
#include "zbus/channels/state_channel.h"
#include "zbus/sensor_msg.h"

#include <zephyr/device.h>
#include <zephyr/drivers/sensor.h>
#include <zephyr/kernel.h>
#include <zephyr/logging/log.h>
#include <zephyr/rtio/rtio.h>

#define QDEC_NODE DT_ALIAS(qdec0)

BUILD_ASSERT(DT_NODE_EXISTS(QDEC_NODE),
	     "Board overlay must provide a 'qdec0' alias pointing to a multi-unit qdec device.");

#define QDEC_UNIT_CHAN(node_id)                                                                    \
	{.chan_type = SENSOR_CHAN_ROTATION, .chan_idx = DT_REG_ADDR(node_id)},

SENSOR_DT_READ_IODEV(qdec_iodev, QDEC_NODE, DT_FOREACH_CHILD(QDEC_NODE, QDEC_UNIT_CHAN));
RTIO_DEFINE_WITH_MEMPOOL(qdec_rtio, 4, 4, 4, 256, sizeof(void *));

BUILD_ASSERT(DT_CHILD_NUM(QDEC_NODE) == 2, "Encoder publisher requires exactly two qdec units.");
#define UNIT_SCALE(node) [DT_REG_ADDR(node)] = 6.283185307f / DT_PROP(node, counts_per_revolution),
#define CHECK_UNIT(node) BUILD_ASSERT(DT_REG_ADDR(node) < 2 && DT_PROP(node, counts_per_revolution) > 0);
DT_FOREACH_CHILD(QDEC_NODE, CHECK_UNIT)
static const float rad_per_count[2] = {DT_FOREACH_CHILD(QDEC_NODE, UNIT_SCALE)};

LOG_MODULE_REGISTER(encoder_publisher, LOG_LEVEL_DBG);

void encoder_publisher_task(void)
{
	const struct device *dev = DEVICE_DT_GET(QDEC_NODE);
	const struct sensor_decoder_api *decoder;
	static struct motor_tracker tracker;
	const int period_ms = CONFIG_KABOT_STATE_MOTOR_PERIOD_MS;
	uint8_t buf[256];

	if (!device_is_ready(dev)) {
		LOG_ERR("qdec device not ready");
		return;
	}
	if (sensor_get_decoder(dev, &decoder) != 0) {
		LOG_ERR("qdec decoder unavailable");
		return;
	}

	LOG_INF("Paired encoder period: %d ms, velocity window: %d ms", period_ms,
		CONFIG_KABOT_MOTOR_VELOCITY_WINDOW_MS);

	while (1) {
		int64_t deadline = k_uptime_get() + period_ms;
		bool complete = true;
		int32_t counts[2];
		struct sensor_q31_data decoded[2] = {0};
		int rc = sensor_read(&qdec_iodev, &qdec_rtio, buf, sizeof(buf));

		if (rc != 0) {
			LOG_WRN_RATELIMIT("sensor_read failed: %d", rc);
			k_sleep(K_TIMEOUT_ABS_MS(deadline));
			continue;
		}

		for (size_t axis = 0; axis < ARRAY_SIZE(decoded); axis++) {
			struct sensor_chan_spec spec = {
				.chan_type = SENSOR_CHAN_ROTATION,
				.chan_idx = axis,
			};
			struct sensor_q31_data data = {0};
			uint32_t fit = 0;

			if (decoder->decode(buf, spec, &fit, 1, &decoded[axis]) != 1) {
				complete = false;
				break;
			}
			spec.chan_type = SENSOR_CHAN_ENCODER_COUNT;
			fit = 0;
			if (decoder->decode(buf, spec, &fit, 1, &data) != 1) {
				complete = false;
				break;
			}
			counts[axis] = data.readings[0].value;
		}

		if (complete) {
			State update = State_init_zero;
			if (motor_sample(&tracker, counts, rad_per_count, decoded[0].header.base_timestamp_ns,
					 period_ms, CONFIG_KABOT_MOTOR_VELOCITY_WINDOW_MS,
					 CONFIG_KABOT_STATE_EFFORT_FRAME_ID,
					 &update) && publish_state_msg(&update, K_MSEC(20)) != 0) {
				LOG_WRN_RATELIMIT("Failed to publish motor telemetry");
			}

			struct sensor_msg msg = {
				.left_encoder = decoded[0],
				.right_encoder = decoded[1],
			};
			int pub_rc = publish_sensor_msg(&msg, K_MSEC(20));
			if (pub_rc != 0) {
				LOG_WRN("Failed to publish encoder tuple: %d", pub_rc);
			}
		} else {
			LOG_WRN("Skipping publish: missing decoded data for one or more encoder "
				"channels");
		}

		k_sleep(K_TIMEOUT_ABS_MS(deadline));
	}
}

K_THREAD_DEFINE(encoder_publisher_task_id, CONFIG_MAIN_STACK_SIZE, encoder_publisher_task, NULL,
		NULL, NULL, 4, 0, 0);
