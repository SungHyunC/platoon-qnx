/* logrow.c - see logrow.h. Pure C11. */
#include "logrow.h"

#include <string.h>

void world_csv_header(FILE *f)
{
    fputs("t_s,truck,s_m,v_mps,a_mps2,u_mps2,gap_m,src,run,collided\n", f);
}

void world_csv_row(FILE *f, const world_row_t *r)
{
    fprintf(f, "%.3f,%u,%.3f,%.4f,%.4f,%.4f,%.3f,%u,%u,%u\n", r->t, r->truck, r->s, r->v, r->a,
            r->u, r->gap, r->src, r->run, r->collided);
}

void truck_csv_header(FILE *f)
{
    fputs("t_s,truck,mode,ctrl_mode,cause,u_ctrl,u_final,gap_m,rr_mps,v_mps,a_mps2,d_safe_m,"
          "margin_m,beacon_age_s,ctrl_age_s,ff_src,ff_u,pred_timeouts,sensor_fail\n",
          f);
}

void truck_csv_row(FILE *f, const truck_row_t *r)
{
    fprintf(f, "%.3f,%u,%u,%u,%u,%.4f,%.4f,%.3f,%.3f,%.4f,%.4f,%.3f,%.3f,%.4f,%.4f,%u,%.4f,%u,%u\n",
            r->t, r->truck, r->mode, r->ctrl_mode, r->cause, r->u_ctrl, r->u_final, r->gap, r->rr,
            r->v, r->a, r->d_safe, r->margin, r->beacon_age, r->ctrl_age, r->ff_src, r->ff_u,
            r->pred_timeouts, r->sensor_fail);
}

void event_csv_header(FILE *f)
{
    fputs("t_s,truck,event,value\n", f);
}

void event_csv_row(FILE *f, const event_row_t *r)
{
    fprintf(f, "%.3f,%d,%s,%.4f\n", r->t, r->truck, r->what, r->value);
}

void v2v_csv_header(FILE *f)
{
    fputs("t_s,sender,seq,recipient,fate,delay_ms\n", f);
}

void v2v_csv_row(FILE *f, const v2v_row_t *r)
{
    fprintf(f, "%.3f,%u,%u,%u,%u,%.1f\n", r->t, r->sender, r->seq, r->recipient, r->fate,
            r->delay_ms);
}

void event_set(event_row_t *e, double t, int truck, const char *what, double value)
{
    e->t = t;
    e->truck = truck;
    strncpy(e->what, what, EVENT_NAME_MAX - 1);
    e->what[EVENT_NAME_MAX - 1] = '\0';
    e->value = value;
}
