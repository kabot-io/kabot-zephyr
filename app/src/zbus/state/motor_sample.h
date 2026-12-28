#pragma once

#include "zbus/state_publish_utils.h"

struct motor_capture {
	uint64_t stamp_ns;
	int32_t counts[2];
};

struct motor_tracker {
	struct motor_capture history[200 / 5];
	size_t next;
	size_t used;
	int64_t total[2];
};

static inline const struct motor_capture *motor_history(const struct motor_tracker *tracker,
						       size_t age)
{
	const size_t capacity = ARRAY_SIZE(tracker->history);

	return &tracker->history[(tracker->next + capacity - age) % capacity];
}

static inline int32_t motor_delta(int32_t current, int32_t previous)
{
	return (int32_t)((uint32_t)current - (uint32_t)previous);
}

static inline bool motor_sample(struct motor_tracker *tracker, const int32_t counts[2],
				const float rad_per_count[2], uint64_t stamp_ns,
				uint32_t period_ms, uint32_t window_ms, const char *frame, State *update)
{
	const struct motor_capture *previous = tracker->used ? motor_history(tracker, 1) : NULL;
	if (previous && stamp_ns <= previous->stamp_ns) {
		return false;
	}

	if (previous && stamp_ns - previous->stamp_ns > 3ULL * period_ms * NSEC_PER_MSEC) {
		tracker->used = 0;
	}
	const uint64_t window_ns = (uint64_t)window_ms * NSEC_PER_MSEC;
	const struct motor_capture *baseline = NULL;
	uint64_t elapsed = 0;
	for (size_t age = 1; age <= tracker->used; age++) {
		const struct motor_capture *candidate = motor_history(tracker, age);
		uint64_t interval = stamp_ns - candidate->stamp_ns;

		if (baseline && interval > window_ns && interval - window_ns > window_ns - elapsed) {
			break;
		}
		baseline = candidate;
		elapsed = interval;
		if (elapsed >= window_ns) {
			break;
		}
	}
	float position[2], velocity[2];

	for (size_t axis = 0; axis < 2; axis++) {
		if (previous) {
			tracker->total[axis] += motor_delta(counts[axis], previous->counts[axis]);
		}
		position[axis] = tracker->total[axis] * rad_per_count[axis];
		if (baseline) {
			int32_t delta = motor_delta(counts[axis], baseline->counts[axis]);
			velocity[axis] = delta * rad_per_count[axis] * 1.0e9f / elapsed;
		}
	}
	tracker->history[tracker->next] = (struct motor_capture){
		.stamp_ns = stamp_ns, .counts = {counts[0], counts[1]},
	};
	tracker->next = (tracker->next + 1) % ARRAY_SIZE(tracker->history);
	tracker->used = MIN(tracker->used + 1, ARRAY_SIZE(tracker->history));

	update->has_motor_position = true;
	update->motor_position.has_header = true;
	update->motor_position.header.stamp = stamp_ns / NSEC_PER_MSEC;
	set_header_frame_id(&update->motor_position.header, frame);
	update->motor_position.has_state = true;
	update->motor_position.state = (Vector2){.x = position[0], .y = position[1]};
	update->has_motor_velocity = baseline != NULL;
	if (baseline) {
		update->motor_velocity = update->motor_position;
		update->motor_velocity.state = (Vector2){.x = velocity[0], .y = velocity[1]};
	}
	return true;
}