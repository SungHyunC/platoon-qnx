/*
 * mlp.h - inference of the learned predictor: a small multilayer perceptron with
 * fixed-size arrays, no allocation and no library. Pure C11.
 *
 * The weights are in mlp_weights.h, written by host/platoon/train_predictor.py.
 * Input: ff_mlp_features() (ff.h). Output: (u(now) - u_0) / FF_U_SCALE.
 */
#ifndef PL_MLP_H
#define PL_MLP_H

#include <stdint.h>

#include "ff.h"

/* One forward pass. */
float mlp_forward(const float x[FF_MLP_NF]);

/* 1 if mlp_weights.h holds trained weights, 0 for the placeholder. */
int mlp_trained(void);

/* Identifier of the weights (hash written by the trainer), for the logs. */
uint32_t mlp_model_id(void);

#endif /* PL_MLP_H */
