#include "nvs.h"
#include "nvs_flash.h"

#include <SDL3/SDL_filesystem.h>

#include <cstdio>
#include <cstring>
#include <fstream>
#include <map>
#include <mutex>
#include <string>
#include <vector>

namespace {

struct NvsEntry {
    nvs_type_t type;
    std::vector<uint8_t> data;
};

struct NvsHandle {
    std::string ns;
    nvs_open_mode_t mode;
};

using NvsNamespace = std::map<std::string, NvsEntry>;

static std::mutex g_nvs_mtx;
static bool g_nvs_initialized = false;
static std::map<std::string, NvsNamespace> g_nvs_store;
static std::map<nvs_handle_t, NvsHandle> g_nvs_handles;
static nvs_handle_t g_next_handle = 1;

static std::string nvs_file_path() {
    const char *base = SDL_GetBasePath();
    if (base != nullptr && base[0] != '\0') {
        return std::string(base) + "rose_nvs.bin";
    }
    return "rose_nvs.bin";
}

static esp_err_t validate_name(const char *name) {
    if (name == nullptr || name[0] == '\0') {
        return ESP_ERR_NVS_INVALID_NAME;
    }
    if (std::strlen(name) >= NVS_KEY_NAME_MAX_SIZE) {
        return ESP_ERR_NVS_KEY_TOO_LONG;
    }
    return ESP_OK;
}

template <typename T>
static bool read_pod(std::ifstream &in, T &out) {
    return static_cast<bool>(in.read(reinterpret_cast<char *>(&out), sizeof(T)));
}

template <typename T>
static void write_pod(std::ofstream &out, const T &val) {
    out.write(reinterpret_cast<const char *>(&val), sizeof(T));
}

static void load_from_disk_locked() {
    g_nvs_store.clear();

    std::ifstream in(nvs_file_path(), std::ios::binary);
    if (!in.is_open()) {
        return;
    }

    char magic[4] = {};
    if (!in.read(magic, 4) || std::memcmp(magic, "RNVS", 4) != 0) {
        return;
    }

    uint32_t version = 0;
    uint32_t ns_count = 0;
    if (!read_pod(in, version) || version != 1 || !read_pod(in, ns_count) || ns_count > 4096) {
        return;
    }

    std::map<std::string, NvsNamespace> loaded;
    for (uint32_t i = 0; i < ns_count; i++) {
        uint16_t ns_len = 0;
        if (!read_pod(in, ns_len) || ns_len == 0 || ns_len >= NVS_KEY_NAME_MAX_SIZE) {
            return;
        }
        std::string ns_name(ns_len, '\0');
        if (!in.read(&ns_name[0], ns_len)) {
            return;
        }

        uint32_t key_count = 0;
        if (!read_pod(in, key_count) || key_count > 16384) {
            return;
        }

        NvsNamespace ns_map;
        for (uint32_t j = 0; j < key_count; j++) {
            uint16_t key_len = 0;
            if (!read_pod(in, key_len) || key_len == 0 || key_len >= NVS_KEY_NAME_MAX_SIZE) {
                return;
            }
            std::string key_name(key_len, '\0');
            if (!in.read(&key_name[0], key_len)) {
                return;
            }

            uint8_t type_byte = 0;
            uint32_t data_len = 0;
            if (!read_pod(in, type_byte) || !read_pod(in, data_len) || data_len > 65536) {
                return;
            }

            std::vector<uint8_t> data(data_len);
            if (data_len > 0 && !in.read(reinterpret_cast<char *>(data.data()), data_len)) {
                return;
            }

            ns_map[std::move(key_name)] = NvsEntry{
                static_cast<nvs_type_t>(type_byte),
                std::move(data),
            };
        }
        loaded[std::move(ns_name)] = std::move(ns_map);
    }

    g_nvs_store = std::move(loaded);
}

static esp_err_t save_to_disk_locked() {
    std::ofstream out(nvs_file_path(), std::ios::binary | std::ios::trunc);
    if (!out.is_open()) {
        return ESP_FAIL;
    }

    out.write("RNVS", 4);
    const uint32_t version = 1;
    write_pod(out, version);

    uint32_t ns_count = 0;
    for (const auto &kv : g_nvs_store) {
        if (!kv.second.empty()) {
            ns_count++;
        }
    }
    write_pod(out, ns_count);

    for (const auto &ns_kv : g_nvs_store) {
        if (ns_kv.second.empty()) {
            continue;
        }
        const uint16_t ns_len = static_cast<uint16_t>(ns_kv.first.size());
        write_pod(out, ns_len);
        out.write(ns_kv.first.data(), ns_len);

        const uint32_t key_count = static_cast<uint32_t>(ns_kv.second.size());
        write_pod(out, key_count);

        for (const auto &key_kv : ns_kv.second) {
            const uint16_t key_len = static_cast<uint16_t>(key_kv.first.size());
            write_pod(out, key_len);
            out.write(key_kv.first.data(), key_len);

            const uint8_t type_byte = static_cast<uint8_t>(key_kv.second.type);
            const uint32_t data_len = static_cast<uint32_t>(key_kv.second.data.size());
            write_pod(out, type_byte);
            write_pod(out, data_len);
            if (data_len > 0) {
                out.write(reinterpret_cast<const char *>(key_kv.second.data.data()), data_len);
            }
        }
    }

    out.flush();
    return out.good() ? ESP_OK : ESP_FAIL;
}

template <typename T>
static esp_err_t nvs_set_scalar(nvs_handle_t handle, const char *key, nvs_type_t type, T value) {
    esp_err_t err = validate_name(key);
    if (err != ESP_OK) {
        return err;
    }

    std::lock_guard<std::mutex> lock(g_nvs_mtx);
    if (!g_nvs_initialized) {
        return ESP_ERR_NVS_NOT_INITIALIZED;
    }
    auto hit = g_nvs_handles.find(handle);
    if (hit == g_nvs_handles.end()) {
        return ESP_ERR_NVS_INVALID_HANDLE;
    }
    if (hit->second.mode == NVS_READONLY) {
        return ESP_ERR_NVS_READ_ONLY;
    }

    std::vector<uint8_t> bytes(sizeof(T));
    std::memcpy(bytes.data(), &value, sizeof(T));
    g_nvs_store[hit->second.ns][key] = NvsEntry{type, std::move(bytes)};
    return ESP_OK;
}

template <typename T>
static esp_err_t nvs_get_scalar(nvs_handle_t handle, const char *key, nvs_type_t type, T *out_value) {
    if (out_value == nullptr) {
        return ESP_ERR_INVALID_ARG;
    }
    esp_err_t err = validate_name(key);
    if (err != ESP_OK) {
        return err;
    }

    std::lock_guard<std::mutex> lock(g_nvs_mtx);
    if (!g_nvs_initialized) {
        return ESP_ERR_NVS_NOT_INITIALIZED;
    }
    auto hit = g_nvs_handles.find(handle);
    if (hit == g_nvs_handles.end()) {
        return ESP_ERR_NVS_INVALID_HANDLE;
    }
    auto nit = g_nvs_store.find(hit->second.ns);
    if (nit == g_nvs_store.end()) {
        return ESP_ERR_NVS_NOT_FOUND;
    }
    auto kit = nit->second.find(key);
    if (kit == nit->second.end()) {
        return ESP_ERR_NVS_NOT_FOUND;
    }
    if (kit->second.type != type || kit->second.data.size() != sizeof(T)) {
        return ESP_ERR_NVS_TYPE_MISMATCH;
    }

    std::memcpy(out_value, kit->second.data.data(), sizeof(T));
    return ESP_OK;
}

static esp_err_t nvs_get_var(nvs_handle_t handle, const char *key, nvs_type_t type,
                             void *out_value, size_t *length) {
    if (length == nullptr) {
        return ESP_ERR_INVALID_ARG;
    }
    esp_err_t err = validate_name(key);
    if (err != ESP_OK) {
        return err;
    }

    std::lock_guard<std::mutex> lock(g_nvs_mtx);
    if (!g_nvs_initialized) {
        return ESP_ERR_NVS_NOT_INITIALIZED;
    }
    auto hit = g_nvs_handles.find(handle);
    if (hit == g_nvs_handles.end()) {
        return ESP_ERR_NVS_INVALID_HANDLE;
    }
    auto nit = g_nvs_store.find(hit->second.ns);
    if (nit == g_nvs_store.end()) {
        return ESP_ERR_NVS_NOT_FOUND;
    }
    auto kit = nit->second.find(key);
    if (kit == nit->second.end()) {
        return ESP_ERR_NVS_NOT_FOUND;
    }
    if (kit->second.type != type) {
        return ESP_ERR_NVS_TYPE_MISMATCH;
    }

    const size_t req = kit->second.data.size();
    if (out_value == nullptr) {
        *length = req;
        return ESP_OK;
    }
    if (*length < req) {
        *length = req;
        return ESP_ERR_NVS_INVALID_LENGTH;
    }
    if (req > 0) {
        std::memcpy(out_value, kit->second.data.data(), req);
    }
    *length = req;
    return ESP_OK;
}

} // namespace

extern "C" {

esp_err_t nvs_flash_init(void) {
    std::lock_guard<std::mutex> lock(g_nvs_mtx);
    if (!g_nvs_initialized) {
        load_from_disk_locked();
        g_nvs_initialized = true;
    }
    return ESP_OK;
}

esp_err_t nvs_flash_deinit(void) {
    std::lock_guard<std::mutex> lock(g_nvs_mtx);
    g_nvs_handles.clear();
    g_nvs_store.clear();
    g_nvs_initialized = false;
    return ESP_OK;
}

esp_err_t nvs_flash_erase(void) {
    std::lock_guard<std::mutex> lock(g_nvs_mtx);
    g_nvs_handles.clear();
    g_nvs_store.clear();
    std::remove(nvs_file_path().c_str());
    return ESP_OK;
}

esp_err_t nvs_open(const char *namespace_name, nvs_open_mode_t open_mode, nvs_handle_t *out_handle) {
    if (out_handle == nullptr) {
        return ESP_ERR_INVALID_ARG;
    }
    esp_err_t err = validate_name(namespace_name);
    if (err != ESP_OK) {
        return err;
    }

    std::lock_guard<std::mutex> lock(g_nvs_mtx);
    if (!g_nvs_initialized) {
        return ESP_ERR_NVS_NOT_INITIALIZED;
    }
    if (open_mode == NVS_READONLY) {
        auto nit = g_nvs_store.find(namespace_name);
        if (nit == g_nvs_store.end() || nit->second.empty()) {
            return ESP_ERR_NVS_NOT_FOUND;
        }
    } else {
        (void)g_nvs_store[namespace_name];
    }

    nvs_handle_t h = g_next_handle++;
    if (h == 0) {
        h = g_next_handle++;
    }
    g_nvs_handles[h] = NvsHandle{namespace_name, open_mode};
    *out_handle = h;
    return ESP_OK;
}

void nvs_close(nvs_handle_t handle) {
    std::lock_guard<std::mutex> lock(g_nvs_mtx);
    g_nvs_handles.erase(handle);
}

esp_err_t nvs_commit(nvs_handle_t handle) {
    std::lock_guard<std::mutex> lock(g_nvs_mtx);
    if (!g_nvs_initialized) {
        return ESP_ERR_NVS_NOT_INITIALIZED;
    }
    auto hit = g_nvs_handles.find(handle);
    if (hit == g_nvs_handles.end()) {
        return ESP_ERR_NVS_INVALID_HANDLE;
    }
    if (hit->second.mode == NVS_READONLY) {
        return ESP_ERR_NVS_READ_ONLY;
    }
    return save_to_disk_locked();
}

esp_err_t nvs_set_i8(nvs_handle_t h, const char *k, int8_t v)   { return nvs_set_scalar(h, k, NVS_TYPE_I8, v); }
esp_err_t nvs_set_u8(nvs_handle_t h, const char *k, uint8_t v)  { return nvs_set_scalar(h, k, NVS_TYPE_U8, v); }
esp_err_t nvs_set_i16(nvs_handle_t h, const char *k, int16_t v) { return nvs_set_scalar(h, k, NVS_TYPE_I16, v); }
esp_err_t nvs_set_u16(nvs_handle_t h, const char *k, uint16_t v){ return nvs_set_scalar(h, k, NVS_TYPE_U16, v); }
esp_err_t nvs_set_i32(nvs_handle_t h, const char *k, int32_t v) { return nvs_set_scalar(h, k, NVS_TYPE_I32, v); }
esp_err_t nvs_set_u32(nvs_handle_t h, const char *k, uint32_t v){ return nvs_set_scalar(h, k, NVS_TYPE_U32, v); }
esp_err_t nvs_set_i64(nvs_handle_t h, const char *k, int64_t v) { return nvs_set_scalar(h, k, NVS_TYPE_I64, v); }
esp_err_t nvs_set_u64(nvs_handle_t h, const char *k, uint64_t v){ return nvs_set_scalar(h, k, NVS_TYPE_U64, v); }

esp_err_t nvs_get_i8(nvs_handle_t h, const char *k, int8_t *v)   { return nvs_get_scalar(h, k, NVS_TYPE_I8, v); }
esp_err_t nvs_get_u8(nvs_handle_t h, const char *k, uint8_t *v)  { return nvs_get_scalar(h, k, NVS_TYPE_U8, v); }
esp_err_t nvs_get_i16(nvs_handle_t h, const char *k, int16_t *v) { return nvs_get_scalar(h, k, NVS_TYPE_I16, v); }
esp_err_t nvs_get_u16(nvs_handle_t h, const char *k, uint16_t *v){ return nvs_get_scalar(h, k, NVS_TYPE_U16, v); }
esp_err_t nvs_get_i32(nvs_handle_t h, const char *k, int32_t *v) { return nvs_get_scalar(h, k, NVS_TYPE_I32, v); }
esp_err_t nvs_get_u32(nvs_handle_t h, const char *k, uint32_t *v){ return nvs_get_scalar(h, k, NVS_TYPE_U32, v); }
esp_err_t nvs_get_i64(nvs_handle_t h, const char *k, int64_t *v) { return nvs_get_scalar(h, k, NVS_TYPE_I64, v); }
esp_err_t nvs_get_u64(nvs_handle_t h, const char *k, uint64_t *v){ return nvs_get_scalar(h, k, NVS_TYPE_U64, v); }

esp_err_t nvs_set_str(nvs_handle_t handle, const char *key, const char *value) {
    if (value == nullptr) {
        return ESP_ERR_INVALID_ARG;
    }
    esp_err_t err = validate_name(key);
    if (err != ESP_OK) {
        return err;
    }

    std::lock_guard<std::mutex> lock(g_nvs_mtx);
    if (!g_nvs_initialized) {
        return ESP_ERR_NVS_NOT_INITIALIZED;
    }
    auto hit = g_nvs_handles.find(handle);
    if (hit == g_nvs_handles.end()) {
        return ESP_ERR_NVS_INVALID_HANDLE;
    }
    if (hit->second.mode == NVS_READONLY) {
        return ESP_ERR_NVS_READ_ONLY;
    }

    const size_t len = std::strlen(value) + 1;
    std::vector<uint8_t> bytes(len);
    std::memcpy(bytes.data(), value, len);
    g_nvs_store[hit->second.ns][key] = NvsEntry{NVS_TYPE_STR, std::move(bytes)};
    return ESP_OK;
}

esp_err_t nvs_get_str(nvs_handle_t handle, const char *key, char *out_value, size_t *length) {
    return nvs_get_var(handle, key, NVS_TYPE_STR, out_value, length);
}

esp_err_t nvs_set_blob(nvs_handle_t handle, const char *key, const void *value, size_t length) {
    if (value == nullptr && length > 0) {
        return ESP_ERR_INVALID_ARG;
    }
    esp_err_t err = validate_name(key);
    if (err != ESP_OK) {
        return err;
    }

    std::lock_guard<std::mutex> lock(g_nvs_mtx);
    if (!g_nvs_initialized) {
        return ESP_ERR_NVS_NOT_INITIALIZED;
    }
    auto hit = g_nvs_handles.find(handle);
    if (hit == g_nvs_handles.end()) {
        return ESP_ERR_NVS_INVALID_HANDLE;
    }
    if (hit->second.mode == NVS_READONLY) {
        return ESP_ERR_NVS_READ_ONLY;
    }

    std::vector<uint8_t> bytes(length);
    if (length > 0) {
        std::memcpy(bytes.data(), value, length);
    }
    g_nvs_store[hit->second.ns][key] = NvsEntry{NVS_TYPE_BLOB, std::move(bytes)};
    return ESP_OK;
}

esp_err_t nvs_get_blob(nvs_handle_t handle, const char *key, void *out_value, size_t *length) {
    return nvs_get_var(handle, key, NVS_TYPE_BLOB, out_value, length);
}

esp_err_t nvs_erase_key(nvs_handle_t handle, const char *key) {
    esp_err_t err = validate_name(key);
    if (err != ESP_OK) {
        return err;
    }

    std::lock_guard<std::mutex> lock(g_nvs_mtx);
    if (!g_nvs_initialized) {
        return ESP_ERR_NVS_NOT_INITIALIZED;
    }
    auto hit = g_nvs_handles.find(handle);
    if (hit == g_nvs_handles.end()) {
        return ESP_ERR_NVS_INVALID_HANDLE;
    }
    if (hit->second.mode == NVS_READONLY) {
        return ESP_ERR_NVS_READ_ONLY;
    }
    auto nit = g_nvs_store.find(hit->second.ns);
    if (nit == g_nvs_store.end()) {
        return ESP_ERR_NVS_NOT_FOUND;
    }
    if (nit->second.erase(key) == 0) {
        return ESP_ERR_NVS_NOT_FOUND;
    }
    return ESP_OK;
}

esp_err_t nvs_erase_all(nvs_handle_t handle) {
    std::lock_guard<std::mutex> lock(g_nvs_mtx);
    if (!g_nvs_initialized) {
        return ESP_ERR_NVS_NOT_INITIALIZED;
    }
    auto hit = g_nvs_handles.find(handle);
    if (hit == g_nvs_handles.end()) {
        return ESP_ERR_NVS_INVALID_HANDLE;
    }
    if (hit->second.mode == NVS_READONLY) {
        return ESP_ERR_NVS_READ_ONLY;
    }
    auto nit = g_nvs_store.find(hit->second.ns);
    if (nit != g_nvs_store.end()) {
        nit->second.clear();
    }
    return ESP_OK;
}

} // extern "C"
