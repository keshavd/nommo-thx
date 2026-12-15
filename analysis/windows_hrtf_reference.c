#include <windows.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <wchar.h>

#if !defined(_M_X64) && !defined(__x86_64__)
#error The original engine uses the x64 Windows ABI.
#endif

enum { BLOCK = 512, BINS = BLOCK * 2 };

static unsigned char *pointer_at(const unsigned char *object, size_t offset) {
    unsigned char *value;
    memcpy(&value, object + offset, sizeof(value));
    return value;
}

static uint32_t word_at(const unsigned char *object, size_t offset) {
    uint32_t value;
    memcpy(&value, object + offset, sizeof(value));
    return value;
}

static uint32_t random_word(uint32_t *state) {
    *state = *state * 1664525u + 1013904223u;
    return *state;
}

static int write_room_reference(const unsigned char *node, unsigned long cicp, FILE *output) {
    const unsigned char *engine = pointer_at(node, 0x38);
    const unsigned char *parameters = pointer_at(engine, 0x48);
    const unsigned char *state = pointer_at(engine, 0x50);
    const unsigned char *cache = pointer_at(state, 0x200);
    const unsigned char *cache_mask = pointer_at(state, 0x288);
    const unsigned char *fft = pointer_at(state, 0x1f8);
    const uint32_t depth = word_at(state, 0x24);
    const uint32_t channels = cicp == 12 ? 8 : (uint32_t)cicp;
    if (word_at(state, 8) != BLOCK || word_at(state, 0x18) != 1 || word_at(state, 0x10) != 0 ||
        !depth || depth > 1024 || word_at(parameters, 0x50) != 0 || pointer_at(parameters, 0xe48) ||
        memcmp(pointer_at(fft, 0x18), pointer_at(fft, 0x28), 2 * BINS * sizeof(float))) {
        fprintf(stderr, "The original room used a branch outside the cached profile\n");
        return 1;
    }
    double cache_gain;
    memcpy(&cache_gain, parameters + 0x58, sizeof(cache_gain));
    const float spectral_gain = (float)cache_gain;
    const uint32_t output_gain = word_at(state, 0x1f0);
    uint32_t count = 0;
    for (uint32_t lag = 0; lag < depth; ++lag) count += cache_mask[lag] != 0;
    const uint32_t header[] = {BLOCK, 48000, (uint32_t)cicp, channels, depth, count};
    if (fwrite("THXROOM1", 8, 1, output) != 1 || fwrite(header, sizeof(header), 1, output) != 1 ||
        fwrite(&spectral_gain, sizeof(spectral_gain), 1, output) != 1 ||
        fwrite(&output_gain, sizeof(output_gain), 1, output) != 1) return 1;
    for (uint32_t channel = 0; channel < channels; ++channel) {
        const unsigned char *source = pointer_at(pointer_at(engine, 0x28), channel * 8);
        const unsigned char *direct = pointer_at(pointer_at(engine, 0x30), channel * 8);
        if (word_at(direct, 0x10) != 0 || word_at(direct, 0x18) != 0 || word_at(direct, 0x28) != 1 ||
            word_at(source, 0x50) != 0 || pointer_at(source, 0xe48)) return 1;
        if (fwrite(node + 0x4c + channel * 16, 16, 1, output) != 1) return 1;
    }
    for (uint32_t i = 0; i < depth; ++i) {
        const uint32_t lag = depth - i - 1;
        if (cache_mask[lag] && (fwrite(&lag, sizeof(lag), 1, output) != 1 ||
            fwrite(pointer_at(cache, i * 8), sizeof(float), 2 * BINS, output) != 2 * BINS)) return 1;
    }
    return 0;
}

static int write_reference(const unsigned char *base, unsigned char *engine,
                           FILE *geometry, FILE *filters, FILE *direct) {
    typedef int (*Pick)(const void *, const double *);
    typedef int (*Ingest)(void *, void *, const float *);
    typedef int (*Update)(void *, void *);
    typedef int (*Convolve)(void *, void *, const void *, const void *, float *, float *, void *);
    Pick pick = (Pick)(base + 0x253ce0);
    Ingest ingest = (Ingest)(base + 0x260010);
    Update update = (Update)(base + 0x25e820);
    Convolve convolve = (Convolve)(base + 0x25c4d0);

    const unsigned char *handle = pointer_at(engine, 0);
    const unsigned char *data = pointer_at(handle, 0x10);
    const unsigned char *prepared = pointer_at(handle, 0x18);
    unsigned char *parameters = pointer_at(pointer_at(engine, 0x28), 0);
    unsigned char *source = pointer_at(pointer_at(engine, 0x30), 0);
    const uint32_t size[] = {word_at(data, 8), word_at(data, 0x10), word_at(data, 0x14)};
    if (size[0] != 836 || size[1] != 256 || size[2] != 6 || word_at(data, 0xc) != 48000 ||
        word_at(prepared, 8) != BLOCK || word_at(source, 8) != BLOCK || word_at(source, 0x28) != 1 ||
        word_at(source, 0x18) != 0 || word_at(source, 0x10) != 0) {
        fprintf(stderr, "Unexpected HRTF table or cached direct source layout\n");
        return 1;
    }

    if (fwrite(size, sizeof(size), 1, geometry) != 1 ||
        fwrite(pointer_at(data, 0x20), sizeof(uint16_t), 360 * 180 * size[2], geometry) != 360 * 180 * size[2] ||
        fwrite(pointer_at(data, 0x28), sizeof(double), size[0], geometry) != size[0] ||
        fwrite(pointer_at(data, 0x30), sizeof(double), size[0], geometry) != size[0] ||
        fwrite(size, sizeof(size), 1, filters) != 1) return 1;

    uint32_t rng = 72193;
    const uint32_t queries = 2000;
    if (fwrite(&queries, sizeof(queries), 1, geometry) != 1) return 1;
    for (uint32_t i = 0; i < queries; ++i) {
        double xyz[3];
        for (size_t axis = 0; axis < 3; ++axis) xyz[axis] = (double)(int32_t)random_word(&rng) / 2147483648.0;
        if (i < 7) {
            memset(xyz, 0, sizeof(xyz));
            if (i < 6) xyz[i / 2] = (i & 1) ? -1.0 : 1.0;
        }
        const int selection = pick(data, xyz);
        if (fwrite(xyz, sizeof(xyz), 1, geometry) != 1 ||
            fwrite(&selection, sizeof(selection), 1, geometry) != 1) return 1;
    }

    for (size_t i = 0; i < size[0]; ++i) {
        const size_t offset = i * sizeof(void *);
        const void *left = pointer_at(pointer_at(data, 0x48), offset);
        const void *right = pointer_at(pointer_at(data, 0x50), offset);
        const void *spectrum = pointer_at(pointer_at(pointer_at(prepared, 0x18), offset), 0);
        if (fwrite(left, sizeof(float), size[1], filters) != size[1] ||
            fwrite(right, sizeof(float), size[1], filters) != size[1] ||
            fwrite(spectrum, sizeof(float), 2 * BINS, filters) != 2 * BINS) return 1;
    }

    const uint32_t header[] = {BLOCK, 24};
    if (fwrite(header, sizeof(header), 1, direct) != 1) return 1;
    const double positions[][3] = {{0.0,-1.0,0.0},{-0.7071,-0.7071,0.0},{-1.0,0.0,0.0},
                                  {0.0,-0.6,0.8},{0.6,0.8,0.0},{0.0,0.0,-1.0}};
    const uint32_t fades[] = {0, 1, 32, 127, BLOCK - 1, BLOCK};
    const double gains[] = {1.0, 0.375, 1.2, 0.0, 0.813, 0.5};
    for (size_t frame = 0; frame < header[1]; ++frame) {
        const size_t step = frame / 2 % 6;
        const uint32_t fade = frame % 2 ? 0 : fades[(step + 1) % 6];
        memcpy(parameters + 0x50, &fade, sizeof(fade));
        memcpy(parameters + 0x60, &gains[step], sizeof(gains[step]));
        memcpy(parameters + 0xa8, positions[step], sizeof(positions[step]));
        const int selection = pick(data, positions[step]);
        float input[BLOCK], left[BLOCK], right[BLOCK];
        for (size_t i = 0; i < BLOCK; ++i) {
            input[i] = (float)((int)(random_word(&rng) >> 16) - 32768) / 262144.0f;
        }
        int error = ingest(parameters, source, input);
        if (!error) error = update(parameters, source);
        if (!error) error = convolve(parameters, source, data, prepared, left, right, NULL);
        if (error) {
            fprintf(stderr, "Original direct renderer failed at block %zu (status %d)\n", frame, error);
            return 1;
        }
        if (fwrite(positions[step], sizeof(positions[step]), 1, direct) != 1 ||
            fwrite(&gains[step], sizeof(gains[step]), 1, direct) != 1 ||
            fwrite(&fade, sizeof(fade), 1, direct) != 1 ||
            fwrite(&selection, sizeof(selection), 1, direct) != 1 ||
            fwrite(input, sizeof(input), 1, direct) != 1 || fwrite(left, sizeof(left), 1, direct) != 1 ||
            fwrite(right, sizeof(right), 1, direct) != 1) return 1;
    }
    return 0;
}

int wmain(int argc, wchar_t **argv) {
    // Use with the official DLL whose digest is checked by inspect_hrtf.py.
    if (argc != 6 && argc != 5) return 1;
    const unsigned long input_cicp = argc == 5 ? wcstoul(argv[4], NULL, 10) : 2;
    if (input_cicp != 2 && input_cicp != 6 && input_cicp != 12) return 1;
    char profile[4096];
    BOOL substituted = FALSE;
    if (!WideCharToMultiByte(CP_ACP, WC_NO_BEST_FIT_CHARS, argv[2], -1, profile,
                            sizeof(profile), NULL, &substituted) || substituted) return 1;
    HMODULE dll = LoadLibraryExW(argv[1], NULL, LOAD_LIBRARY_SEARCH_DLL_LOAD_DIR | LOAD_LIBRARY_SEARCH_DEFAULT_DIRS);
    if (!dll) return 1;
    const unsigned char *base = (const unsigned char *)dll;
    typedef void (*SetPath)(const char *);
    typedef const void *(*Room)(int);
    typedef const void *(*Cicp)(uint64_t);
    typedef void *(*Init)(void *, uint64_t, unsigned char);
    typedef void *(*Construct)(void *, int, uint64_t, const void *, const void *, uint64_t,
                               unsigned char, const void *, uint64_t, const void *, const void *);
    typedef void (*Destroy)(void *);
    typedef void (*Shutdown)(void);
    typedef void (*Process)(void *, const float *const *, float *const *);
#define EXPORT(type, name) (type)(void *)GetProcAddress(dll, name)
    SetPath set_path = EXPORT(SetPath, "?setConfigurationPath@Spatial@thx@@SAXQEBD@Z");
    Room get_room = EXPORT(Room, "?getInstance@Room@thx@@SAPEBU12@W4type@12@@Z");
    Construct construct = EXPORT(Construct, "??0Spatial@thx@@QEAA@W4ListeningMode@01@_KQEBUEmitterConfiguration@1@21_NQEBE1AEBURoom@1@AEBVEngineSpecific@spatial@1@@Z");
    Destroy destroy = EXPORT(Destroy, "??1Spatial@thx@@QEAA@XZ");
    Shutdown shutdown = EXPORT(Shutdown, "?shutdown@Spatial@thx@@SAXXZ");
    Process process = EXPORT(Process, "?process@Spatial@thx@@QEAAXPEBQEBMQEBQEAM@Z");
#undef EXPORT
    if (!set_path || !get_room || !destroy || !shutdown || (const unsigned char *)construct != base + 0x214870 ||
        (const unsigned char *)process != base + 0x228210) return 1;
    FILE *geometry = _wfopen(argv[3], L"wb");
    FILE *filters = argc == 6 ? _wfopen(argv[4], L"wb") : NULL;
    FILE *direct = argc == 6 ? _wfopen(argv[5], L"wb") : NULL;
    if (!geometry || (argc == 6 && (!filters || !direct))) return 1;
    Cicp cicp = (Cicp)(base + 0x3b81c0);
    Init init = (Init)(base + 0x20a480);
    Destroy destroy_options = (Destroy)(base + 0x20a600);
    uint64_t options[8] = {0}, spatial[8] = {0};
    set_path(profile);
    init(options, 0, 0);
    construct(spatial, 11, BLOCK, cicp(input_cicp), cicp(2), 48000, 0, NULL, 0, get_room(0), options);
    unsigned char *node = pointer_at(pointer_at((const unsigned char *)spatial, 0), 0);
    int status;
    if (argc == 6) {
        status = write_reference(base, pointer_at(node, 0x38), geometry, filters, direct);
        status |= fclose(filters) != 0;
        status |= fclose(direct) != 0;
    } else {
        float input[BLOCK], left[BLOCK], right[BLOCK];
        const float *planes[] = {input, input, input, input, input, input, input, input};
        float *out[] = {left, right};
        uint32_t rng = 72193;
        for (size_t i = 0; i < BLOCK; ++i) input[i] = (float)((int)(random_word(&rng) >> 16) - 32768) / 262144.0f;
        process(spatial, planes, out);
        status = write_room_reference(node, input_cicp, geometry);
    }
    status |= fclose(geometry) != 0;
    destroy(spatial);
    destroy_options(options);
    shutdown();
    FreeLibrary(dll);
    return status;
}
