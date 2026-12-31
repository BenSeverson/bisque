#include "profile_json.h"
#include "firing_engine_shared.h"
#include <math.h>
#include <stdio.h>
#include <string.h>

bool profile_from_json(const cJSON *root, firing_profile_t *out)
{
    memset(out, 0, sizeof(*out));

    const cJSON *j;
    j = cJSON_GetObjectItem(root, "id");
    if (j && j->valuestring) {
        strncpy(out->id, j->valuestring, FIRING_ID_LEN - 1);
    }
    j = cJSON_GetObjectItem(root, "name");
    if (j && j->valuestring) {
        strncpy(out->name, j->valuestring, FIRING_NAME_LEN - 1);
    }
    j = cJSON_GetObjectItem(root, "description");
    if (j && j->valuestring) {
        strncpy(out->description, j->valuestring, FIRING_DESC_LEN - 1);
    }
    j = cJSON_GetObjectItem(root, "maxTemp");
    if (j) {
        out->max_temp = (float)j->valuedouble;
    }
    j = cJSON_GetObjectItem(root, "estimatedDuration");
    if (j) {
        out->estimated_duration = (uint32_t)j->valuedouble;
    }

    cJSON *segs = cJSON_GetObjectItem(root, "segments");
    if (segs && cJSON_IsArray(segs)) {
        int count = cJSON_GetArraySize(segs);
        if (count > FIRING_MAX_SEGMENTS) {
            count = FIRING_MAX_SEGMENTS;
        }
        out->segment_count = count;
        for (int i = 0; i < count; i++) {
            cJSON *seg = cJSON_GetArrayItem(segs, i);
            j = cJSON_GetObjectItem(seg, "id");
            if (j && j->valuestring) {
                strncpy(out->segments[i].id, j->valuestring, FIRING_ID_LEN - 1);
            }
            j = cJSON_GetObjectItem(seg, "name");
            if (j && j->valuestring) {
                strncpy(out->segments[i].name, j->valuestring, FIRING_NAME_LEN - 1);
            }
            j = cJSON_GetObjectItem(seg, "rampRate");
            if (j) {
                out->segments[i].ramp_rate = (float)j->valuedouble;
            }
            j = cJSON_GetObjectItem(seg, "targetTemp");
            if (j) {
                out->segments[i].target_temp = (float)j->valuedouble;
            }
            j = cJSON_GetObjectItem(seg, "holdTime");
            if (j) {
                out->segments[i].hold_time = (uint16_t)j->valuedouble;
            }
        }
    }

    return out->id[0] != '\0';
}

bool validate_profile(const firing_profile_t *p, float max_safe, char *err, size_t errlen)
{
    if (p->segment_count == 0 || p->segment_count > FIRING_MAX_SEGMENTS) {
        snprintf(err, errlen, "Invalid segment_count: %u", p->segment_count);
        return false;
    }
    if (p->max_temp > 0.0f && p->max_temp > max_safe) {
        snprintf(err, errlen, "Profile max_temp %.0f exceeds safe limit %.0f", p->max_temp, max_safe);
        return false;
    }
    for (uint8_t i = 0; i < p->segment_count; i++) {
        const firing_segment_t *s = &p->segments[i];
        if (!isfinite(s->target_temp) || s->target_temp <= 0.0f) {
            snprintf(err, errlen, "Segment %u: invalid target_temp", i);
            return false;
        }
        if (s->target_temp > max_safe) {
            snprintf(err, errlen, "Segment %u target %.0f exceeds safe limit %.0f", i, s->target_temp, max_safe);
            return false;
        }
        if (!isfinite(s->ramp_rate) || s->ramp_rate == 0.0f) {
            snprintf(err, errlen, "Segment %u: invalid ramp_rate", i);
            return false;
        }
    }
    /* Ramp direction must match each segment's target relative to where it
       begins. Segment 0's start is the (unknown-at-save-time) kiln temperature,
       so it is skipped here via a non-finite seed and re-checked at firing
       start; inter-segment inconsistencies are fully determined by the profile
       and caught now. */
    int bad_seg = firing_first_bad_ramp_sign(p, NAN);
    if (bad_seg >= 0) {
        snprintf(err, errlen, "Segment %d: ramp direction contradicts its target", bad_seg);
        return false;
    }
    return true;
}
