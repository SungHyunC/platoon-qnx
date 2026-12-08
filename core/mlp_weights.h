/*
 * mlp_weights.h - PLACEHOLDER. Replaced by host/platoon/train_predictor.py.
 * All weights zero: the network predicts no change, i.e. it behaves like FF_ZOH.
 */
#ifndef PL_MLP_WEIGHTS_H
#define PL_MLP_WEIGHTS_H

#define MLP_TRAINED  0
#define MLP_MODEL_ID 0u
#define MLP_NF 18
#define MLP_H1 32
#define MLP_H2 32

static const float mlp_x_mean[MLP_NF] = { 0 };
static const float mlp_x_std[MLP_NF] = { 1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1 };
static const float mlp_w1[MLP_H1][MLP_NF] = { { 0 } };
static const float mlp_b1[MLP_H1] = { 0 };
static const float mlp_w2[MLP_H2][MLP_H1] = { { 0 } };
static const float mlp_b2[MLP_H2] = { 0 };
static const float mlp_w3[MLP_H2] = { 0 };
static const float mlp_b3 = 0.0f;

#endif /* PL_MLP_WEIGHTS_H */
