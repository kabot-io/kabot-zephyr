#pragma once

#include "zbus/state_publish_utils.h"
#include <zephyr/drivers/sensor/vl53l0x.h>

static inline bool read_distance(const struct device *dev, const char *frame, StateScalar *sample)
{
	struct sensor_value status, distance;

	if (sensor_sample_fetch(dev) != 0 ||
	    sensor_channel_get(dev, (enum sensor_channel)SENSOR_CHAN_VL53L0X_RANGE_STATUS,
			       &status) != 0 || status.val1 != 0 ||
	    sensor_channel_get(dev, SENSOR_CHAN_DISTANCE, &distance) != 0) {
		return false;
	}

	sample->has_header = true;
	sample->header.stamp = state_now_stamp_ms();
	set_header_frame_id(&sample->header, frame);
	sample->state = MIN(sensor_value_to_float(&distance), 2.0f);
	return true;
}