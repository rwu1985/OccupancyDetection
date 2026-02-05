#pragma once

typedef struct {
    float estimate;     // Current state estimate
    float error;        // Estimation error covariance
    float q;            // Process noise covariance
    float r;            // Measurement noise covariance
    int initialized;    // Whether first measurement has been received
} kalman_state_t;

/**
 * Initialize a Kalman filter state.
 * @param state Filter state to initialize
 * @param q Process noise covariance (default 0.1)
 * @param r Measurement noise covariance (default 6.0)
 */
void kalman_init(kalman_state_t *state, float q, float r);

/**
 * Update the filter with a new measurement.
 * @param state Filter state
 * @param measurement New RSSI measurement
 * @return Filtered estimate
 */
float kalman_update(kalman_state_t *state, float measurement);
