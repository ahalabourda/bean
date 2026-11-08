#pragma once
#include "obs/ObsInternals.h"
namespace bean::obs
{
using namespace detail;
struct LibObsRecorderEngine::ObsApi
{
    bool (*obs_startup)(const char *, const char *, void *) = nullptr;
    void (*obs_shutdown)() = nullptr;
    void (*base_set_log_handler)(void (*)(int, const char *, va_list, void *), void *) = nullptr;
    void (*obs_add_data_path)(const char *) = nullptr;
    bool (*obs_reset_audio)(const obs_audio_info *) = nullptr;
    int (*obs_reset_video)(obs_video_info *) = nullptr;
    void (*obs_add_module_path)(const char *, const char *) = nullptr;
    int (*obs_open_module)(void **, const char *, const char *) = nullptr;
    bool (*obs_init_module)(void *) = nullptr;
    void (*obs_post_load_modules)() = nullptr;
    void (*obs_log_loaded_modules)() = nullptr;

    void *(*obs_data_create)() = nullptr;
    void (*obs_data_release)(void *) = nullptr;
    void (*obs_data_set_string)(void *, const char *, const char *) = nullptr;
    void (*obs_data_set_int)(void *, const char *, long long) = nullptr;
    void (*obs_data_set_bool)(void *, const char *, bool) = nullptr;

    void *(*obs_source_create)(const char *, const char *, void *, void *) = nullptr;
    void (*obs_source_release)(void *) = nullptr;
    void (*obs_source_filter_add)(void *, void *) = nullptr;
    void (*obs_source_filter_remove)(void *, void *) = nullptr;
    void *(*obs_source_get_filter_by_name)(void *, const char *) = nullptr;
    void (*obs_source_update)(void *, void *) = nullptr;
    void (*obs_set_output_source)(uint32_t, void *) = nullptr;

    void *(*obs_scene_create)(const char *) = nullptr;
    void (*obs_scene_release)(void *) = nullptr;
    void *(*obs_scene_add)(void *, void *) = nullptr;
    void *(*obs_scene_get_source)(const void *) = nullptr;
    void (*obs_sceneitem_set_pos)(void *, const obs_vec2 *) = nullptr;
    void (*obs_sceneitem_set_scale)(void *, const obs_vec2 *) = nullptr;
    void (*obs_sceneitem_set_order)(void *, int) = nullptr;
    void (*obs_sceneitem_set_visible)(void *, bool) = nullptr;

    void *(*obs_output_create)(const char *, const char *, void *, void *) = nullptr;
    void (*obs_output_release)(void *) = nullptr;
    void *(*obs_output_get_signal_handler)(void *) = nullptr;
    void (*signal_handler_connect)(void *, const char *, void (*)(void *, void *), void *) = nullptr;
    void (*signal_handler_disconnect)(void *, const char *, void (*)(void *, void *), void *) = nullptr;
    bool (*calldata_get_data)(const void *, const char *, void *, size_t) = nullptr;
    bool (*obs_output_start)(void *) = nullptr;
    void (*obs_output_stop)(void *) = nullptr;
    void (*obs_output_force_stop)(void *) = nullptr;
    const char *(*obs_output_get_last_error)(void *) = nullptr;

    void *(*obs_video_encoder_create)(const char *, const char *, void *, void *) = nullptr;
    void *(*obs_audio_encoder_create)(const char *, const char *, void *, size_t, void *) = nullptr;
    void (*obs_encoder_release)(void *) = nullptr;
    void (*obs_encoder_set_video)(void *, void *) = nullptr;
    void (*obs_encoder_set_audio)(void *, void *) = nullptr;
    void *(*obs_get_video)() = nullptr;
    void *(*obs_get_audio)() = nullptr;

    void (*obs_output_set_video_encoder)(void *, void *) = nullptr;
    void (*obs_output_set_audio_encoder)(void *, void *, size_t) = nullptr;
};

} // namespace bean::obs
