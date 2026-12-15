#include <windows.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <wchar.h>

#if !defined(_M_X64) && !defined(__x86_64__)
#error The original engine uses the x64 Windows ABI.
#endif

typedef void *(*InitOptions)(void *, uint64_t, unsigned char);
typedef const void *(*Lookup)(uint64_t);
typedef const void *(*GetRoom)(int);
typedef void (*SetPath)(const char *);
typedef void *(*Construct)(void *, int, uint64_t, const void *, const void *, uint64_t,
                           unsigned char, const void *, uint64_t, const void *, const void *);
typedef void (*Destroy)(void *);
typedef void (*Shutdown)(void);
typedef uint64_t (*Property)(const void *);
typedef void (*Process)(void *, const float *const *, float *const *);
typedef void (*SetHeadRotation)(void *, const float *);

struct HeadRotation {
    size_t block;
    float quaternion[4];
    SetHeadRotation apply;
};

static int render(FILE *input, FILE *output, Process process, void *spatial, size_t block, size_t channels,
                  const struct HeadRotation *rotation) {
    float *samples = calloc(block * (channels * 2 + 2), sizeof(float));
    if (!samples) return 1;
    const float *planes[8] = {0};
    for (size_t channel = 0; channel < channels; ++channel) {
        planes[channel] = samples + block * (channels + channel);
    }
    float *out[] = {samples + block * channels * 2, samples + block * (channels * 2 + 1)};
    const size_t frame_size = channels * sizeof(float);
    size_t remaining;
    size_t block_index = 0;
    int status = 0;
    while ((remaining = fread(samples, 1, block * frame_size, input))) {
        if (remaining % frame_size) {
            status = 1;
            break;
        }
        const size_t frames = remaining / frame_size;
        for (size_t channel = 0; channel < channels; ++channel) {
            float *plane = samples + block * (channels + channel);
            for (size_t i = 0; i < frames; ++i) plane[i] = samples[channels * i + channel];
            memset(plane + frames, 0, (block - frames) * sizeof(float));
        }
        if (rotation && block_index == rotation->block) rotation->apply(spatial, rotation->quaternion);
        process(spatial, planes, out);
        ++block_index;
        for (size_t i = 0; i < frames; ++i) {
            samples[2 * i] = out[0][i];
            samples[2 * i + 1] = out[1][i];
        }
        if (fwrite(samples, 2 * sizeof(float), frames, output) != frames) {
            status = 1;
            break;
        }
    }
    free(samples);
    return status || ferror(input);
}

static int run(HMODULE dll, const char *profile_directory, FILE *input, FILE *output,
               int mode, size_t block, uint64_t cicp, size_t channels, struct HeadRotation *rotation) {
#define EXPORT(type, name) (type)(void *)GetProcAddress(dll, name)
    const unsigned char *base = (const unsigned char *)dll;
    SetPath set_path = EXPORT(SetPath, "?setConfigurationPath@Spatial@thx@@SAXQEBD@Z");
    GetRoom get_room = EXPORT(GetRoom, "?getInstance@Room@thx@@SAPEBU12@W4type@12@@Z");
    Construct construct = EXPORT(Construct, "??0Spatial@thx@@QEAA@W4ListeningMode@01@_KQEBUEmitterConfiguration@1@21_NQEBE1AEBURoom@1@AEBVEngineSpecific@spatial@1@@Z");
    Property frames = EXPORT(Property, "?frameSize@Spatial@thx@@QEBA_KXZ");
    Property rate = EXPORT(Property, "?samplingRate@Spatial@thx@@QEBA_KXZ");
    Process process = EXPORT(Process, "?process@Spatial@thx@@QEAAXPEBQEBMQEBQEAM@Z");
    Destroy destroy = EXPORT(Destroy, "??1Spatial@thx@@QEAA@XZ");
    Shutdown shutdown = EXPORT(Shutdown, "?shutdown@Spatial@thx@@SAXXZ");
    if (rotation) {
        rotation->apply = EXPORT(SetHeadRotation, "?setHeadRotation@Spatial@thx@@QEAAXAEBUJPLQuarternion@2@@Z");
        if (!rotation->apply) return 1;
    }
#undef EXPORT
    if (!set_path || !get_room || !frames || !rate || !destroy || !shutdown ||
        (const unsigned char *)construct != base + 0x214870 ||
        (const unsigned char *)process != base + 0x228210) {
        fprintf(stderr, "Unexpected exports for THX v3.2.6.0\n");
        return 1;
    }
    InitOptions options_init = (InitOptions)(base + 0x20a480);
    Destroy options_destroy = (Destroy)(base + 0x20a600);
    Lookup get_cicp = (Lookup)(base + 0x3b81c0);
    uint64_t options[8] = {0};
    uint64_t spatial[8] = {0};
    set_path(profile_directory);
    const void *stereo = get_cicp(2);
    const void *input_layout = get_cicp(cicp);
    const void *room = get_room(0);
    if (!stereo || !input_layout || !room) {
        fprintf(stderr, "Original emitter or room lookup failed\n");
        return 1;
    }
    options_init(options, 0, 0);
    construct(spatial, mode, block, input_layout, stereo, 48000, 0, NULL, 0, room, options);
    int status = 1;
    if (frames(spatial) == block && rate(spatial) == 48000) {
        status = render(input, output, process, spatial, block, channels, rotation);
    } else {
        fprintf(stderr, "Original engine reported a different block size or sample rate\n");
    }
    destroy(spatial);
    options_destroy(options);
    shutdown();
    return status;
}

int wmain(int argc, wchar_t **argv) {
    // windows_reference.py checks the DLL digest and prepares the raw PCM files.
    if (argc != 8 && argc != 13) return 1;
    const int mode = (int)wcstol(argv[5], NULL, 10);
    const unsigned long block = wcstoul(argv[6], NULL, 10);
    const unsigned long cicp = wcstoul(argv[7], NULL, 10);
    if ((mode != 11 && mode != 13 && mode != 14 && mode != 15) || !block || block > 16384 ||
        (cicp != 2 && (mode != 11 || (cicp != 6 && cicp != 12)))) return 1;
    const size_t channels = cicp == 12 ? 8 : cicp;
    struct HeadRotation rotation = {0};
    if (argc == 13) {
        if (mode != 11) return 1;
        rotation.block = wcstoull(argv[8], NULL, 10);
        for (size_t i = 0; i < 4; ++i) rotation.quaternion[i] = wcstof(argv[9 + i], NULL);
    }

    char profile_directory[4096];
    BOOL substituted = FALSE;
    if (!WideCharToMultiByte(CP_ACP, WC_NO_BEST_FIT_CHARS, argv[2], -1, profile_directory,
                            sizeof(profile_directory), NULL, &substituted) || substituted) {
        fprintf(stderr, "The profile path cannot be represented in the engine's Windows code page\n");
        return 1;
    }
    HMODULE dll = LoadLibraryExW(argv[1], NULL, LOAD_LIBRARY_SEARCH_DLL_LOAD_DIR | LOAD_LIBRARY_SEARCH_DEFAULT_DIRS);
    if (!dll) {
        fprintf(stderr, "Original DLL load failed with Windows error %lu\n", GetLastError());
        return 1;
    }
    FILE *input = _wfopen(argv[3], L"rb");
    FILE *output = _wfopen(argv[4], L"wb");
    int status = 1;
    if (input && output) {
        status = run(dll, profile_directory, input, output, mode, block, cicp, channels,
                     argc == 13 ? &rotation : NULL);
    } else {
        fprintf(stderr, "Cannot open the raw PCM files\n");
    }
    if (input) fclose(input);
    if (output && fclose(output) != 0) status = 1;
    FreeLibrary(dll);
    return status;
}
