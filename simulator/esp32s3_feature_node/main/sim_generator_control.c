#include "sim_generator_control.h"

#include <math.h>
#include <stdlib.h>

#include "freertos/FreeRTOS.h"
#include "freertos/queue.h"

#define SIM_GENERATOR_COMMAND_QUEUE_LEN 4U

typedef enum {
    GENERATOR_COMMAND_PARAMS,
    GENERATOR_COMMAND_MANUAL,
    GENERATOR_COMMAND_NOISE,
    GENERATOR_COMMAND_RESET
} generator_command_type_t;

typedef struct {
    generator_command_type_t type;
    sim_profile_t profile;
    sim_profile_config_t params;
    float delta;
    float std_dev;
    float sad;
    uint32_t requested_at_ms;
} generator_command_t;

struct sim_generator_control {
    QueueHandle_t queue;
};

static esp_err_t enqueue(sim_generator_control_t *control,
                         const generator_command_t *command)
{
    if (control == NULL || command == NULL) return ESP_ERR_INVALID_ARG;
    return xQueueSend(control->queue, command, 0) == pdTRUE
               ? ESP_OK
               : ESP_ERR_NO_MEM;
}

esp_err_t sim_generator_control_init(sim_generator_control_t **control_out)
{
    if (control_out == NULL) return ESP_ERR_INVALID_ARG;
    sim_generator_control_t *control = calloc(1, sizeof(*control));
    if (control == NULL) return ESP_ERR_NO_MEM;
    control->queue =
        xQueueCreate(SIM_GENERATOR_COMMAND_QUEUE_LEN, sizeof(generator_command_t));
    if (control->queue == NULL) return ESP_ERR_NO_MEM;
    *control_out = control;
    return ESP_OK;
}

esp_err_t sim_generator_control_enqueue_params(
    sim_generator_control_t *control, sim_profile_t profile,
    const sim_profile_config_t *params, uint32_t requested_at_ms)
{
    if (!sim_generator_params_valid(profile, params)) {
        return ESP_ERR_INVALID_ARG;
    }
    const generator_command_t command = {
        .type = GENERATOR_COMMAND_PARAMS,
        .profile = profile,
        .params = *params,
        .requested_at_ms = requested_at_ms,
    };
    return enqueue(control, &command);
}

esp_err_t sim_generator_control_enqueue_manual(
    sim_generator_control_t *control, float delta, float std_dev, float sad,
    uint32_t requested_at_ms)
{
    if (!isfinite(delta) || !isfinite(std_dev) || !isfinite(sad)) {
        return ESP_ERR_INVALID_ARG;
    }
    const generator_command_t command = {
        .type = GENERATOR_COMMAND_MANUAL,
        .delta = delta,
        .std_dev = std_dev,
        .sad = sad,
        .requested_at_ms = requested_at_ms,
    };
    return enqueue(control, &command);
}

esp_err_t sim_generator_control_enqueue_noise(
    sim_generator_control_t *control, float noise)
{
    if (!isfinite(noise) || noise < 0.0f) return ESP_ERR_INVALID_ARG;
    const generator_command_t command = {
        .type = GENERATOR_COMMAND_NOISE,
        .delta = noise,
    };
    return enqueue(control, &command);
}

esp_err_t sim_generator_control_enqueue_reset(
    sim_generator_control_t *control, uint32_t requested_at_ms)
{
    const generator_command_t command = {
        .type = GENERATOR_COMMAND_RESET,
        .requested_at_ms = requested_at_ms,
    };
    return enqueue(control, &command);
}

void sim_generator_control_apply_pending(sim_generator_control_t *control,
                                         sim_generator_t *generator)
{
    if (control == NULL || generator == NULL) return;
    generator_command_t command;
    while (xQueueReceive(control->queue, &command, 0) == pdTRUE) {
        switch (command.type) {
        case GENERATOR_COMMAND_PARAMS:
            (void)sim_generator_set_params(
                generator, command.profile, &command.params,
                command.requested_at_ms);
            break;
        case GENERATOR_COMMAND_MANUAL:
            (void)sim_generator_set_manual_targets(
                generator, command.delta, command.std_dev, command.sad,
                command.requested_at_ms);
            break;
        case GENERATOR_COMMAND_NOISE:
            (void)sim_generator_set_noise(generator, command.delta);
            break;
        case GENERATOR_COMMAND_RESET:
            sim_generator_reset(generator, command.requested_at_ms);
            break;
        }
    }
}
