// SPDX-License-Identifier: PolyForm-Shield-1.0.0
#pragma once
// MeterShm.hpp — shared-memory metering contract, layout v2. This header is
// the shared contract, duplicated per plugin (like DenormalGuard.hpp); the
// reference copy lives in nxstrip-dpf. The on-disk layout must never diverge.
// Spec: docs/superpowers/specs/2026-06-13-meter-shm-pipeline-design.md
//
// One fixed-size 4 KiB segment ("/nexus-meters"), created by whoever arrives
// first (plugin or bridge). Backed by a POSIX shm object on unix/macOS and by a
// Win32 named file-mapping (pagefile-backed section) on Windows — the byte
// layout is identical on every platform:
//
//   Header  { uint32 magic = 'NXMT' (0x4E584D54); uint32 version = 2;
//             uint32 nslots = 32; uint32 _pad[13]; }   // 64 B, one cache line
//   Slot[32]{ uint32 frame_counter;  // writer increments after each publish;
//                                    // 0 = never written
//             uint32 flags;          // bit0 = claimed
//             float  values[8];      // [0]=peak L, [1]=peak R,
//                                    // [2..7] reserved / GR
//             uint32 _pad[6]; }      // slot = 64 B (v2, one cache line)
//
// Writer protocol (single writer per slot). API divergence from the nxstrip
// reference: map() is split from the slot claim so the segment can be mapped
// unconditionally in the plugin CONSTRUCTOR (non-RT; sushi applies
// initial_state at a moment that is not guaranteed to precede activate(), so
// gating the mapping on activate() loses the pinned slot). claim() is RT-safe
// and may be called lazily from run() when the slot param changes:
//   map()     — non-RT (constructor): open + size + map, idempotent header
//               init. Any failure -> writer stays disabled for the plugin's
//               lifetime (claim()/publish() become no-ops); never throws.
//               unmap in the destructor via close().
//   claim()   — RT-safe: selects the slot and atomically sets its claimed
//               flag (one atomic RMW on mapped memory, no syscall). A slot
//               change at runtime claims the new slot and deliberately does
//               NOT unclaim the old one: unclaiming from RT would buy nothing
//               (readers key on frame_counter movement to detect live slots),
//               and a restart clears stale claims since the running writer
//               re-asserts its own.
//   publish() — RT-safe: relaxed atomic stores of values, then a release
//               increment of frame_counter. No locks, syscalls or allocation.
//   close()   — non-RT (destructor): clear the current claim, unmap.
//               The segment itself is never unlinked (readers outlive us).
//               NOTE (Windows): a pagefile-backed named section is reclaimed by
//               the OS when the LAST handle closes — unlike a POSIX /dev/shm
//               object it does NOT persist after the writer detaches with no
//               reader attached. In the 7.4 supervised-child topology a reader
//               is normally attached, so this only means "engine down" reads as
//               section-absent (reader gets NotFound and retries) rather than a
//               frozen-but-present last-values segment as on POSIX.
// open(slot) = map() + claim(slot) is kept for compatibility with the
// nxstrip activate()-time idiom.
// Reader protocol: map read-only, acquire-load frame_counter, read values.
// Tearing across two floats is acceptable for meters.
//
// The segment name is overridable via the NEXUS_METERS_NAME env var (read at
// map() time, non-RT) so host tests can use a private segment. On Windows the
// POSIX-style name ("/nexus-meters") is normalized to a Win32 object name
// ("Local\\nexus-meters", per-session) — see winObjectName().
//
// PLATFORM ATOMICS (story 7.2): the RT publish/claim path uses inline helpers
// (nxmeter::detail::*). On GCC/Clang — the Bela device (-std=c++14), Linux and
// macOS builds — they expand to the SAME __atomic_* builtins this header has
// always used, so the on-device RT codegen is UNCHANGED (no soak needed). Only
// MSVC (the Windows desktop host, which never compiles on the device) takes the
// std::atomic_ref path, which requires /std:c++20 for that build.

#include <cstddef>
#include <cstdint>
#include <cstdlib>
#include <cstring>

#if defined(_WIN32)
#define NXMETER_HAVE_SHM 1
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif
// NOGDI drops <wingdi.h>, whose macros (e.g. ALTERNATE) collide with DSP enum
// members — this header is pulled in by InputCore.h ahead of the graindr/etc.
// headers, so windows.h must not leak GDI macros into them. NOBITMAP keeps
// later multimedia headers such as <mmreg.h> from naming bitmap structs that
// NOGDI deliberately removed.
#ifndef NOGDI
#define NOGDI
#endif
#ifndef NOBITMAP
#define NOBITMAP
#endif
#include <windows.h>
#include <string>
#elif defined(__unix__) || defined(__APPLE__)
#define NXMETER_HAVE_SHM 1
#include <fcntl.h>
#include <sys/mman.h>
#include <sys/stat.h>
#include <unistd.h>
#else
#define NXMETER_HAVE_SHM 0
#endif

#if defined(_MSC_VER)
#include <atomic> // std::atomic_ref (requires /std:c++20 for the MSVC build)
#endif

namespace nxmeter {

constexpr uint32_t kMagic        = 0x4E584D54u; // 'NXMT'
constexpr uint32_t kVersion      = 2u;
constexpr uint32_t kNumSlots     = 32u;
constexpr uint32_t kSlotValues   = 8u;
constexpr uint32_t kFlagClaimed  = 1u << 0;
constexpr size_t   kSegmentSize  = 4096; // fixed 4 KiB file
constexpr const char* kDefaultName = "/nexus-meters";
constexpr const char* kNameEnvVar  = "NEXUS_METERS_NAME";

struct alignas(64) Header {   // v2: padded to one 64 B cache line so Slot[0] is cache-aligned
    uint32_t magic;
    uint32_t version;
    uint32_t nslots;
    uint32_t _pad[13];
};

struct alignas(64) Slot {     // v2: one cache line per slot -> no cross-core false sharing
    uint32_t frame_counter;
    uint32_t flags;
    float    values[kSlotValues];
    uint32_t _pad[6];
};

static_assert(sizeof(Header) == 64, "meter shm header must be 64 bytes (v2 cache-line)");
static_assert(sizeof(Slot)   == 64, "meter shm slot must be 64 bytes (v2 cache-line)");
static_assert(offsetof(Header, magic)   == 0,  "layout v2");
static_assert(offsetof(Header, version) == 4,  "layout v2");
static_assert(offsetof(Header, nslots)  == 8,  "layout v2");
static_assert(offsetof(Slot, frame_counter) == 0, "layout v2");
static_assert(offsetof(Slot, flags)         == 4, "layout v2");
static_assert(offsetof(Slot, values)        == 8, "layout v2");
static_assert(sizeof(Header) + kNumSlots * sizeof(Slot) <= kSegmentSize,
              "header + 32 slots must fit the 4 KiB segment");

namespace detail {

// 32-bit atomic primitives used by the RT publish/claim path. On GCC/Clang
// these ARE the __atomic_* builtins the header has always used (identical
// codegen on the Bela device, Linux, macOS and mingw). MSVC gets a
// std::atomic_ref implementation with the same memory orders — it only ever
// compiles in the Windows desktop host (MSVC), so the device -std=c++14 build is
// untouched.
#if defined(_MSC_VER)
inline void storeRelaxed(uint32_t* p, uint32_t v) noexcept
{ std::atomic_ref<uint32_t>(*p).store(v, std::memory_order_relaxed); }
inline void storeRelease(uint32_t* p, uint32_t v) noexcept
{ std::atomic_ref<uint32_t>(*p).store(v, std::memory_order_release); }
inline void fetchOrRelease(uint32_t* p, uint32_t v) noexcept
{ std::atomic_ref<uint32_t>(*p).fetch_or(v, std::memory_order_release); }
inline void fetchAndRelease(uint32_t* p, uint32_t v) noexcept
{ std::atomic_ref<uint32_t>(*p).fetch_and(v, std::memory_order_release); }
inline void fetchAddRelease(uint32_t* p, uint32_t v) noexcept
{ std::atomic_ref<uint32_t>(*p).fetch_add(v, std::memory_order_release); }
// Reader side (non-RT): the acquire load of frame_counter the protocol above
// prescribes. Same split as the writers; readers must not spell std::atomic_ref
// themselves — Apple clang on the macos-14 CI runner has no libc++ atomic_ref.
inline uint32_t loadAcquire(const uint32_t* p) noexcept
{ return std::atomic_ref<uint32_t>(*const_cast<uint32_t*>(p)).load(std::memory_order_acquire); }
#else
inline void storeRelaxed(uint32_t* p, uint32_t v) noexcept
{ __atomic_store_n(p, v, __ATOMIC_RELAXED); }
inline void storeRelease(uint32_t* p, uint32_t v) noexcept
{ __atomic_store_n(p, v, __ATOMIC_RELEASE); }
inline void fetchOrRelease(uint32_t* p, uint32_t v) noexcept
{ __atomic_fetch_or(p, v, __ATOMIC_RELEASE); }
inline void fetchAndRelease(uint32_t* p, uint32_t v) noexcept
{ __atomic_fetch_and(p, v, __ATOMIC_RELEASE); }
inline void fetchAddRelease(uint32_t* p, uint32_t v) noexcept
{ __atomic_fetch_add(p, v, __ATOMIC_RELEASE); }
inline uint32_t loadAcquire(const uint32_t* p) noexcept
{ return __atomic_load_n(p, __ATOMIC_ACQUIRE); }
#endif

} // namespace detail

#if NXMETER_HAVE_SHM

// Single-writer publisher for one slot of the shared meter segment.
// All mapping work happens in map()/close() (non-RT); claim() and publish()
// are RT-safe and platform-independent (they touch only mapped memory via the
// detail:: atomics).
class MeterShmWriter {
public:
    MeterShmWriter() = default;
    ~MeterShmWriter() { close(); }

    MeterShmWriter(const MeterShmWriter&)            = delete;
    MeterShmWriter& operator=(const MeterShmWriter&) = delete;

    // Non-RT (constructor). Maps the segment, creating it if needed, and
    // initializes the header. Does NOT claim a slot. Returns false (writer
    // disabled, claim()/publish() no-op) on any failure.
    bool map() noexcept
    {
        close();

        const char* env  = std::getenv(kNameEnvVar);
        const char* name = (env != nullptr && env[0] != '\0') ? env : kDefaultName;

#if defined(_WIN32)
        const std::string obj = winObjectName(name);
        // Pagefile-backed named section. Returns a handle to the existing
        // object if another process created it first (ERROR_ALREADY_EXISTS),
        // matching the "whoever arrives first" POSIX behaviour.
        mapHandle_ = ::CreateFileMappingA(INVALID_HANDLE_VALUE, nullptr,
                                          PAGE_READWRITE, 0,
                                          (DWORD)kSegmentSize, obj.c_str());
        if (mapHandle_ == nullptr)
            return false;

        void* base = ::MapViewOfFile(mapHandle_, FILE_MAP_ALL_ACCESS, 0, 0,
                                     kSegmentSize);
        if (base == nullptr) {
            ::CloseHandle(mapHandle_);
            mapHandle_ = nullptr;
            return false;
        }
        base_ = static_cast<unsigned char*>(base);
#else
        const int fd = ::shm_open(name, O_CREAT | O_RDWR, 0666);
        if (fd < 0)
            return false;

        // Size the segment. On macOS ftruncate fails (EINVAL) on an existing
        // shm object, so tolerate the failure as long as the segment is
        // already large enough.
        struct stat st;
        if (::fstat(fd, &st) != 0) { ::close(fd); return false; }
        if (st.st_size < (off_t)kSegmentSize) {
            if (::ftruncate(fd, (off_t)kSegmentSize) != 0) {
                if (::fstat(fd, &st) != 0 || st.st_size < (off_t)kSegmentSize) {
                    ::close(fd);
                    return false;
                }
            }
        }

        void* base = ::mmap(nullptr, kSegmentSize, PROT_READ | PROT_WRITE,
                            MAP_SHARED, fd, 0);
        ::close(fd); // mapping keeps its own reference
        if (base == MAP_FAILED)
            return false;

        base_ = static_cast<unsigned char*>(base);
#endif

        // Idempotent header init: every writer stores the same constants, so
        // racing with another opener is harmless.
        Header* hdr = header();
        detail::storeRelaxed(&hdr->magic,   kMagic);
        detail::storeRelaxed(&hdr->version, kVersion);
        detail::storeRelease(&hdr->nslots,  kNumSlots);
        return true;
    }

    bool isMapped() const noexcept { return base_ != nullptr; }

    // RT-safe. Selects `slot` and asserts its claimed flag (single atomic RMW
    // on mapped memory, no syscall). Out-of-range slot or unmapped segment ->
    // publishing disabled until the next valid claim. Does not unclaim a
    // previously claimed slot (see header comment).
    void claim(int slot) noexcept
    {
        if (base_ == nullptr || slot < 0 || slot >= (int)kNumSlots) {
            slot_ = nullptr;
            return;
        }
        slot_ = slotPtr((uint32_t)slot);
        detail::fetchOrRelease(&slot_->flags, kFlagClaimed);
    }

    // Non-RT. nxstrip-compatible: map (if needed) and claim in one call.
    bool open(int slot) noexcept
    {
        if (slot < 0 || slot >= (int)kNumSlots)
            return false;
        if (base_ == nullptr && !map())
            return false;
        claim(slot);
        return slot_ != nullptr;
    }

    bool isOpen() const noexcept { return slot_ != nullptr; }

    // RT-safe: relaxed stores of up to kSlotValues values, then a release
    // increment of frame_counter (seqlock-lite; we are the only writer).
    void publish(const float* values, uint32_t count) noexcept
    {
        if (slot_ == nullptr)
            return;
        if (count > kSlotValues)
            count = kSlotValues;
        for (uint32_t i = 0; i < count; ++i)
            storeFloat(&slot_->values[i], values[i]);
        detail::fetchAddRelease(&slot_->frame_counter, 1u);
    }

    // nxstrip-compatible two-value form (peak L / peak R).
    void publish(float peakL, float peakR) noexcept
    {
        const float v[2] = { peakL, peakR };
        publish(v, 2);
    }

    // Non-RT. Clears the current claim and unmaps (the segment persists).
    void close() noexcept
    {
        if (slot_ != nullptr) {
            detail::fetchAndRelease(&slot_->flags, ~kFlagClaimed);
            slot_ = nullptr;
        }
        if (base_ != nullptr) {
#if defined(_WIN32)
            ::UnmapViewOfFile(base_);
#else
            ::munmap(base_, kSegmentSize);
#endif
            base_ = nullptr;
        }
#if defined(_WIN32)
        if (mapHandle_ != nullptr) {
            ::CloseHandle(mapHandle_);
            mapHandle_ = nullptr;
        }
#endif
    }

private:
    Header* header() const noexcept
    {
        return reinterpret_cast<Header*>(base_);
    }

    Slot* slotPtr(uint32_t i) const noexcept
    {
        return reinterpret_cast<Slot*>(base_ + sizeof(Header) + i * sizeof(Slot));
    }

    // Relaxed 32-bit atomic store of a float's bits (the atomic primitives want
    // an integral type; bit-copy keeps it portable across gcc/clang/msvc).
    static void storeFloat(float* dst, float v) noexcept
    {
        uint32_t bits;
        std::memcpy(&bits, &v, sizeof(bits));
        detail::storeRelaxed(reinterpret_cast<uint32_t*>(dst), bits);
    }

#if defined(_WIN32)
    // Map a POSIX-style segment name ("/nexus-meters") to a Win32 object name.
    // Strip a single leading '/', prepend the per-session "Local\\" prefix
    // (no privilege required, unlike "Global\\"). A name already containing a
    // backslash is taken verbatim so callers can force "Global\\..." if needed.
    static std::string winObjectName(const char* name) noexcept
    {
        std::string s(name != nullptr ? name : "");
        if (s.find('\\') != std::string::npos)
            return s;
        if (!s.empty() && s.front() == '/')
            s.erase(s.begin());
        return std::string("Local\\") + s;
    }
    void* mapHandle_ = nullptr; // HANDLE from CreateFileMappingA
#endif

    unsigned char* base_ = nullptr;
    Slot*          slot_ = nullptr;
};

#else // !NXMETER_HAVE_SHM — exotic host (neither Win32 nor POSIX): no-op writer.

class MeterShmWriter {
public:
    bool map() noexcept { return false; }
    bool isMapped() const noexcept { return false; }
    void claim(int) noexcept {}
    bool open(int) noexcept { return false; }
    bool isOpen() const noexcept { return false; }
    void publish(const float*, uint32_t) noexcept {}
    void publish(float, float) noexcept {}
    void close() noexcept {}
};

#endif // NXMETER_HAVE_SHM

} // namespace nxmeter
