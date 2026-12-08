/* mlp.c - see mlp.h. Pure C11. */
#include "mlp.h"

#include "mlp_weights.h"

#if MLP_NF != FF_MLP_NF
#error "mlp_weights.h was trained for a different feature vector"
#endif

static float act(float x)
{
    return x > 0.0f ? x : 0.0f; /* ReLU */
}

float mlp_forward(const float x[FF_MLP_NF])
{
    float in[MLP_NF], h1[MLP_H1], h2[MLP_H2], y;
    int i, j;

    for (i = 0; i < MLP_NF; i++) in[i] = (x[i] - mlp_x_mean[i]) / mlp_x_std[i];
    for (j = 0; j < MLP_H1; j++) {
        float s = mlp_b1[j];

        for (i = 0; i < MLP_NF; i++) s += mlp_w1[j][i] * in[i];
        h1[j] = act(s);
    }
    for (j = 0; j < MLP_H2; j++) {
        float s = mlp_b2[j];

        for (i = 0; i < MLP_H1; i++) s += mlp_w2[j][i] * h1[i];
        h2[j] = act(s);
    }
    y = mlp_b3;
    for (i = 0; i < MLP_H2; i++) y += mlp_w3[i] * h2[i];
    return y;
}

int mlp_trained(void)
{
    return MLP_TRAINED;
}

uint32_t mlp_model_id(void)
{
    return MLP_MODEL_ID;
}
