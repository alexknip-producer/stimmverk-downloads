// SPDX-License-Identifier: GPL-3.0-only
#include "VoiceData.h"
#include "Sc01Decode.h"
#include "ResourceDirectory.h"
#include <algorithm>
#include <array>
#include <atomic>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <mutex>
#include <string>
#include <vector>
#ifdef _WIN32
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <bcrypt.h>
#elif defined(__APPLE__)
#include <CommonCrypto/CommonDigest.h>
#else
#include <openssl/evp.h>
#endif

namespace {
namespace fs = std::filesystem;
sc01_phone scStorage[64];
ssi_row ssiStorage[64];
std::atomic<const sc01_phone*> scRows{nullptr};
std::atomic<const ssi_row*> ssiRows{nullptr};
static_assert(decltype(scRows)::is_always_lock_free && decltype(ssiRows)::is_always_lock_free);
std::mutex loaderMutex;
using Bytes = std::vector<uint8_t>;

fs::path userDirectory()
{
#ifdef _WIN32
    auto base = _wgetenv(L"LOCALAPPDATA");
    if (base && fs::path(base).is_absolute()) return fs::path(base) / L"STIMMVERK/roms";
#else
    auto home = std::getenv("HOME");
#ifndef __APPLE__
    auto data = std::getenv("XDG_DATA_HOME");
    if (data && fs::path(data).is_absolute()) return fs::path(data) / "STIMMVERK/roms";
#endif
    if (home && fs::path(home).is_absolute()) {
#ifdef __APPLE__
        return fs::path(home) / "Library/Application Support/STIMMVERK/roms";
#else
        return fs::path(home) / ".local/share/STIMMVERK/roms";
#endif
    }
#endif
    return {};
}

std::string digest(const Bytes& b, bool sha1)
{
    unsigned char hash[32]{};
    const unsigned size = sha1 ? 20 : 32;
#ifdef _WIN32
    BCRYPT_ALG_HANDLE provider{};
    if (BCryptOpenAlgorithmProvider(&provider, sha1 ? BCRYPT_SHA1_ALGORITHM : BCRYPT_SHA256_ALGORITHM,
                                    nullptr, 0) < 0) return {};
    auto status = BCryptHash(provider, nullptr, 0, const_cast<PUCHAR>(b.data()),
                             static_cast<ULONG>(b.size()), hash, size);
    BCryptCloseAlgorithmProvider(provider, 0);
    if (status < 0) return {};
#elif defined(__APPLE__)
    if (sha1) CC_SHA1(b.data(), static_cast<CC_LONG>(b.size()), hash);
    else CC_SHA256(b.data(), static_cast<CC_LONG>(b.size()), hash);
#else
    if (!EVP_Digest(b.data(), b.size(), hash, nullptr, sha1 ? EVP_sha1() : EVP_sha256(), nullptr)) return {};
#endif
    constexpr char digits[] = "0123456789abcdef";
    std::string result;
    for (unsigned i=0; i<size; ++i) {
        result += digits[hash[i] >> 4];
        result += digits[hash[i] & 15];
    }
    return result;
}

unsigned crc32(const Bytes& data)
{
    uint32_t crc = ~0u;
    for (auto byte : data) {
        crc ^= byte;
        for (int bit=0; bit<8; ++bit)
            crc = (crc >> 1) ^ ((crc & 1) ? 0xedb88320u : 0u);
    }
    return ~crc;
}

const char* filename(int model) { return model==JV_VTRX_SV01 ? "sc01.bin" : "ssi263a.bin"; }

bool valid(int model, const Bytes& bytes)
{
    if (model==JV_VTRX_SV01)
        return bytes.size()==512 && crc32(bytes)==0x528d1c57 &&
               digest(bytes,true)=="268b5884dce04e49e2376df3e2dc82e852b708c1";
    if (bytes.size()==512)
        return digest(bytes,false)=="101d129a5f104e6190f2eca518bbf9ef65bf4ff92684d29eba56d9641aa02b0a";
    return bytes.size()==2048 &&
           digest(bytes,false)=="9c3bba73319e1ed3652c85dac19874df04cbb72e62fdd63d6cbd7b34ff81f941";
}

bool persist(const fs::path& dest, const Bytes& bytes)
{
    fs::create_directories(dest.parent_path());
    // A unique sibling directory keeps simultaneous DAW processes independent.
    fs::path scratch;
    for (unsigned i=0; i<1024; ++i) {
        scratch = dest.parent_path() / (".import-" + std::to_string(i));
        if (fs::create_directory(scratch)) break;
        if (i==1023) return false;
    }
    auto tmp = scratch / dest.filename();
    std::ofstream out(tmp, std::ios::binary);
    out.write(reinterpret_cast<const char*>(bytes.data()), bytes.size());
    out.close();
    bool ok = false;
    if (out) {
#ifdef _WIN32
        ok = MoveFileExW(tmp.c_str(),dest.c_str(),MOVEFILE_REPLACE_EXISTING|MOVEFILE_WRITE_THROUGH)!=0;
#else
        std::error_code ec;
        fs::rename(tmp,dest,ec);
        ok = !ec;
#endif
    }
    std::error_code ec;
    fs::remove(tmp,ec);
    fs::remove(scratch,ec);
    return ok;
}

const char* load(int model, const fs::path& path, bool install)
{
    std::error_code ec;
    if (!fs::is_regular_file(path,ec)) return "File not found";
    std::ifstream in(path,std::ios::binary);
    Bytes bytes(2049);
    in.read(reinterpret_cast<char*>(bytes.data()),bytes.size());
    bytes.resize(static_cast<size_t>(in.gcount()));
    if (in.bad() || !valid(model,bytes)) return "Invalid file or unsupported chip revision";
    if (install) {
        auto dir = userDirectory();
        if (dir.empty() || !persist(dir/filename(model),bytes)) return "Cannot save voice data";
    }
    if (!jv_voice_available(model)) {
        if (model==JV_VTRX_SV01) {
            decodeSc01(bytes.data(),scStorage);
            scRows.store(scStorage,std::memory_order_release);
        } else {
            for (unsigned i=0; i<64; ++i) std::copy_n(bytes.data()+8*i,8,ssiStorage[i]);
            ssiRows.store(ssiStorage,std::memory_order_release);
        }
    }
    return nullptr;
}
}
const sc01_phone* jv_sc01_rows() { return scRows.load(std::memory_order_acquire); }
const ssi_row* jv_ssi_rows() { return ssiRows.load(std::memory_order_acquire); }
int jv_voice_available(int model)
{
    if (model==JV_VTRX_SV01) return jv_sc01_rows()!=nullptr;
    if (model==JV_VTRX_SV02) return jv_ssi_rows()!=nullptr;
    return 1;
}
void jv_find_voice_data()
{
    try {
        std::lock_guard<std::mutex> lock(loaderMutex);
        auto portable = stimmverkResourceDirectory();
        if (!portable.empty()) portable /= "roms";
        std::vector<fs::path> directories{userDirectory(), portable};
#ifdef __APPLE__
        directories.emplace_back("/Library/Application Support/STIMMVERK/roms");
#endif
        for (const auto& dir : directories)
            for (int model : {JV_VTRX_SV01,JV_VTRX_SV02})
                if (!dir.empty() && !jv_voice_available(model)) load(model,dir/filename(model),false);
    } catch (const std::exception&) { /* Other voices remain available. */ }
}
const char* jv_import_voice_data(int model, const char* name, int directory)
{
    if (!name || (model!=JV_VTRX_SV01 && model!=JV_VTRX_SV02)) return "Select a chip model";
    try {
        std::lock_guard<std::mutex> lock(loaderMutex);
        auto path = fs::u8path(name);
        return load(model,directory ? path/filename(model) : path,true);
    } catch (const std::exception&) { return "Cannot access voice data"; }
}
