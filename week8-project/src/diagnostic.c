#include "diagnostic.h"

void diagnostic_run(const diagnostic_input_t *input,
                   diagnostic_report_t *report)
{
    if (input == NULL || report == NULL ||
        input->temp_state == NULL || input->cfg == NULL) {
        return;
    }

    float temperature = temperature_get(input->temp_state);

    report->cpu = DIAGNOSTIC_OK;
    report->memory = DIAGNOSTIC_OK;

    report->temperature =
        (temperature > input->cfg->temp_max ||
         temperature < input->cfg->temp_min)
            ? DIAGNOSTIC_WARN
            : DIAGNOSTIC_OK;

    report->network =
        input->client_count > input->client_warn_threshold
            ? DIAGNOSTIC_WARN
            : DIAGNOSTIC_OK;
}