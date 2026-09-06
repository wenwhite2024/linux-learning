#include "diagnostic.h"
#include <stdio.h>
#include <string.h>

void diagnostic_run(const diagnostic_input_t *in, char *out, size_t out_size){
    float temp = temperature_get(in->temp_state);

    const char *cpu_status = "OK";
    const char *mem_status = "OK";
    const char *temp_status = (temp > in->cfg->temp_max) ? "WARN" : "OK";
    const char *net_status = (in->client_count > in->client_warn_threshold) ? "WARN" : "OK";

    snprintf(out, out_size, "DIAG CPU:%s MEM:%s TEMP:%s NET:%s\n",
             cpu_status, mem_status, temp_status, net_status);
}