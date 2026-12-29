#ifndef CLI_REPORT_H
#define CLI_REPORT_H

#include "biox.h"

void cli_numeric_report(const bx_summary *s, int sample, int json);
bx_status cli_groups_report(const bx_groups *groups, bx_slice label, int sample, int json);
void cli_schema_report(const bx_schema *schema, int json);
void cli_freq_report(const bx_freq *freq, int json);

#endif
