#include "zbus/channels/state_channel.h"
#include "zbus/state_publish_utils.h"

#include <zephyr/kernel.h>
#include <zephyr/logging/log.h>

LOG_MODULE_REGISTER(sim_distance_publisher, LOG_LEVEL_DBG);

void sim_distance_publisher_task(void)
{
	LOG_INF("Sim distance publisher active: %d ms", CONFIG_KABOT_STATE_DISTANCE_PERIOD_MS);

	while (true) {
		const uint64_t stamp = state_now_stamp_ms();
		State state = State_init_zero;

		state.has_distance_left = true;
		state.has_distance_center = true;
		state.has_distance_right = true;
		state.distance_left.has_header = true;
		state.distance_center.has_header = true;
		state.distance_right.has_header = true;
		state.distance_left.header.stamp = stamp;
		state.distance_center.header.stamp = stamp;
		state.distance_right.header.stamp = stamp;
		set_header_frame_id(&state.distance_left.header, CONFIG_KABOT_STATE_DISTANCE_LEFT_FRAME_ID);
		set_header_frame_id(&state.distance_center.header, CONFIG_KABOT_STATE_DISTANCE_CENTER_FRAME_ID);
		set_header_frame_id(&state.distance_right.header, CONFIG_KABOT_STATE_DISTANCE_RIGHT_FRAME_ID);
		state.distance_left.state = random_rangef(0.05f, 2.0f);
		state.distance_center.state = random_rangef(0.05f, 2.0f);
		state.distance_right.state = random_rangef(0.05f, 2.0f);

		int rc = publish_state_msg(&state, K_MSEC(CONFIG_KABOT_STATE_DISTANCE_PERIOD_MS));
		if (rc != 0) {
			LOG_WRN("Failed to publish simulated distance state: %d", rc);
		}

		k_sleep(K_MSEC(CONFIG_KABOT_STATE_DISTANCE_PERIOD_MS));
	}
}

K_THREAD_DEFINE(sim_distance_publisher_task_id, CONFIG_MAIN_STACK_SIZE, sim_distance_publisher_task,
		NULL, NULL, NULL, 4, 0, 0);
