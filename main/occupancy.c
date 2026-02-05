#include "occupancy.h"
#include "device_tracker.h"
#include <math.h>

int occupancy_get_occupant_count(void)
{
    int total = 0;
    int count = 0;
    const tracked_device_t *devices = device_tracker_get_devices(&count);

    for (int i = 0; i < count; i++) {
        if (devices[i].active && devices[i].is_occupant) {
            total++;
        }
    }
    return total;
}

int occupancy_get_estimate(void)
{
    int occupants = occupancy_get_occupant_count();
    float estimate = (float)occupants / MULTIPLICITY_FACTOR;
    return (int)roundf(estimate);
}
