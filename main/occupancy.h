#pragma once

#define MULTIPLICITY_FACTOR 1.6f

/**
 * Get the number of devices classified as occupants (dwell > threshold).
 */
int occupancy_get_occupant_count(void);

/**
 * Get estimated number of people (occupant devices / multiplicity factor).
 */
int occupancy_get_estimate(void);
