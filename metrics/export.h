#ifndef SCHEDSIM_EXPORT_H
#define SCHEDSIM_EXPORT_H

#include "runner.h"

#include <stdio.h>

/* Write full simulation output (schema_version 1) as JSON. */
int export_sim_json(FILE *fp, const Workload *wl, const SimConfig *cfg, const SimBatch *batch);

/* Write summary comparison CSV table. */
int export_summary_csv(FILE *fp, const SimBatch *batch);

/* Write per-process metrics CSV table for all algorithms in batch. */
int export_processes_csv(FILE *fp, const SimBatch *batch);

/* Write human-readable CLI summary table. */
int export_summary_text(FILE *fp, const Workload *wl, const SimConfig *cfg, const SimBatch *batch);

#endif /* SCHEDSIM_EXPORT_H */
