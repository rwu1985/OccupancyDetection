#include "kalman.h"

void kalman_init(kalman_state_t *state, float q, float r)
{
    state->estimate = 0.0f;
    state->error = 1.0f;
    state->q = q;
    state->r = r;
    state->initialized = 0;
}

float kalman_update(kalman_state_t *state, float measurement)
{
    if (!state->initialized) {
        state->estimate = measurement;
        state->error = 1.0f;
        state->initialized = 1;
        return state->estimate;
    }

    /* Prediction step (state model is constant, so predict = previous) */
    state->error += state->q;

    /* Update step */
    float gain = state->error / (state->error + state->r);
    state->estimate += gain * (measurement - state->estimate);
    state->error *= (1.0f - gain);

    return state->estimate;
}
