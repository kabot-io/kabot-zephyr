#include "zbus/channels/state_channel.h"
#include "distance_sample.h"

#include <zephyr/device.h>
#include <zephyr/drivers/gpio.h>
#include <zephyr/kernel.h>
#include <zephyr/logging/log.h>

LOG_MODULE_REGISTER(distance_publisher, LOG_LEVEL_DBG);

BUILD_ASSERT(IS_ENABLED(CONFIG_VL53L0X_RECONFIGURE_ADDRESS));

struct distance_sensor {
	const struct device *dev;
	struct gpio_dt_spec xshut;
	const char *frame;
};

static K_MUTEX_DEFINE(address_lock);
static bool address_blocked;

static bool start_sensor(const struct distance_sensor *sensor)
{
	k_mutex_lock(&address_lock, K_FOREVER);
	bool started = false;

	if (!address_blocked) {
		started = device_is_ready(sensor->dev) && sensor_sample_fetch(sensor->dev) == 0;
		if (!started) {
			LOG_ERR("Failed to start %s", sensor->frame);
			if (!gpio_is_ready_dt(&sensor->xshut) ||
			    gpio_pin_configure_dt(&sensor->xshut, GPIO_OUTPUT_ACTIVE) < 0) {
				address_blocked = true;
				LOG_ERR("Cannot isolate %s; stopping address assignment", sensor->frame);
			}
		}
	}
	k_mutex_unlock(&address_lock);
	return started;
}

static void distance_worker(void *context, void *unused1, void *unused2)
{
	const struct distance_sensor *sensor = context;
	State state = State_init_zero;
	StateScalar *sample;

	if (!start_sensor(sensor)) {
		return;
	}
	if (sensor->dev == DEVICE_DT_GET(DT_ALIAS(kabot_distance_left))) {
		state.has_distance_left = true;
		sample = &state.distance_left;
	} else if (sensor->dev == DEVICE_DT_GET(DT_ALIAS(kabot_distance_center))) {
		state.has_distance_center = true;
		sample = &state.distance_center;
	} else {
		state.has_distance_right = true;
		sample = &state.distance_right;
	}

	while (true) {
		int64_t deadline = k_uptime_get() + CONFIG_KABOT_STATE_DISTANCE_PERIOD_MS;

		if (read_distance(sensor->dev, sensor->frame, sample) &&
		    publish_state_msg(&state, K_MSEC(CONFIG_KABOT_STATE_DISTANCE_PERIOD_MS)) != 0) {
			LOG_WRN_RATELIMIT("Failed to publish %s", sensor->frame);
		}
		k_sleep(K_TIMEOUT_ABS_MS(deadline));
	}
}

#define DISTANCE_WORKER(side, frame_id)                                                        \
	static struct distance_sensor side = {                                                 \
		.dev = DEVICE_DT_GET(DT_ALIAS(kabot_distance_##side)),                         \
		.xshut = GPIO_DT_SPEC_GET(DT_ALIAS(kabot_distance_##side), xshut_gpios),       \
		.frame = frame_id,                                                             \
	};                                                                                     \
	K_THREAD_DEFINE(distance_##side##_id, CONFIG_KABOT_DISTANCE_PUBLISHER_STACK_SIZE,       \
			distance_worker, &side, NULL, NULL, 4, 0, 0)

DISTANCE_WORKER(left, CONFIG_KABOT_STATE_DISTANCE_LEFT_FRAME_ID);
DISTANCE_WORKER(center, CONFIG_KABOT_STATE_DISTANCE_CENTER_FRAME_ID);
DISTANCE_WORKER(right, CONFIG_KABOT_STATE_DISTANCE_RIGHT_FRAME_ID);
