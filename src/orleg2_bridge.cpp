// license:BSD-3-Clause
// copyright-holders:leoric

#include "orleg2_bridge.hpp"

#include <algorithm>
#include <cstring>
#include <filesystem>
#include <stdexcept>

#include "sta_loader.hpp"

namespace pgm2 {

namespace {

// Hardware P1 bitmask constants
constexpr uint8_t kBtnUp    = 1;
constexpr uint8_t kBtnDown  = 2;
constexpr uint8_t kBtnLeft  = 4;
constexpr uint8_t kBtnRight = 8;
constexpr uint8_t kBtnA     = 16;
constexpr uint8_t kBtnB     = 32;
constexpr uint8_t kBtnC     = 64;
constexpr uint8_t kBtnD     = 128;

// Verified :mainram offsets for Oriental Legend 2 (orleg2_104cn)
constexpr uint32_t kRamIllusion       = 0x020000u;
constexpr uint32_t kRamCamX           = 0x02003Cu;
constexpr uint32_t kRamTimer          = 0x0201BEu;
constexpr uint32_t kRamScrollLocked   = 0x0201C4u;
constexpr uint32_t kRamPickupListHead = 0x0201F4u;
constexpr uint32_t kRamStageEvent     = 0x020200u;
constexpr uint32_t kRamRoomMinX       = 0x020202u;
constexpr uint32_t kRamRoomMinY       = 0x020204u;
constexpr uint32_t kRamRoomMaxX       = 0x020206u;
constexpr uint32_t kRamRoomMaxY       = 0x020208u;
constexpr uint32_t kRamWalkMinY       = 0x02023Au;
constexpr uint32_t kRamMapWidth       = 0x02023Cu;
constexpr uint32_t kRamGoTimer        = 0x020466u;
constexpr uint32_t kRamIlluElem       = 0x0204A0u;
constexpr uint32_t kRamIlluTimer      = 0x0204BAu;
constexpr uint32_t kRamTick           = 0x056BDCu;
constexpr uint32_t kRamWorldX         = 0x056BF0u;
constexpr uint32_t kRamLaneY          = 0x056BF2u;
constexpr uint32_t kRamHeightZ        = 0x056BF4u;
constexpr uint32_t kRamAnim           = 0x056BFCu;
constexpr uint32_t kRamP1ActTmr       = 0x056C14u;
constexpr uint32_t kRamP1ActSt        = 0x056C22u;
constexpr uint32_t kRamHp             = 0x056C40u;
constexpr uint32_t kRamP1KdWake       = 0x056C6Au;
constexpr uint32_t kRamFacing         = 0x056C9Cu;
constexpr uint32_t kRamState          = 0x056C9Eu;
constexpr uint32_t kRamCharId         = 0x056CD4u;
constexpr uint32_t kRamP1Burst        = 0x056D5Au;
constexpr uint32_t kRamP1Invul        = 0x056D60u;
constexpr uint32_t kRamMpOrbs         = 0x056DCCu;
constexpr uint32_t kRamLives          = 0x056EACu;
constexpr uint32_t kRamRabbitTimer    = 0x05F65Cu;
constexpr uint32_t kRamGold           = 0x05F764u;
constexpr uint32_t kRamSubstage       = 0x05F76Au;
constexpr uint32_t kRamLevel          = 0x05F76Eu;
constexpr uint32_t kRamRoomId         = 0x05F776u;
constexpr uint32_t kRamMaxHp          = 0x05F778u;
constexpr uint32_t kRamScore100       = 0x05F784u;
constexpr uint32_t kRamMpBar          = 0x05F78Eu;
constexpr uint32_t kRamStageId        = 0x05F7BEu;
constexpr uint32_t kRamItemMenuOpen   = 0x060114u;
constexpr uint32_t kRamItemWheelSt    = 0x06011Bu;
constexpr uint32_t kRamBagSlot0       = 0x06011Eu;
constexpr uint32_t kRamItemId         = 0x06011Fu;
constexpr uint32_t kRamItemCount      = 0x060120u;

constexpr uint32_t kEnemySlot0    = 0x054708u;
constexpr uint32_t kEnemyStride   = 0x0002DCu;
constexpr int      kEnemySlots    = 12;

constexpr uint32_t kProjSlot0     = 0x03F214u;
constexpr uint32_t kProjStride    = 0x000144u;
constexpr int      kProjScanCnt   = 32;
constexpr int      kProjWireCnt   = 8;
constexpr int      kPickupWireCnt = 6;
constexpr uint32_t kOwnerEnmMin   = 0x200546C0u;
constexpr uint32_t kOwnerEnmMax   = 0x20056A00u;
constexpr uint32_t kOwnerP1       = 0x20056BD4u;

constexpr uint32_t kWukongIdle    = 0x101EED20u;

inline void put_u8(uint8_t*& p, uint8_t v) {
    *p++ = v;
}

inline void put_u16(uint8_t*& p, uint16_t v) {
    std::memcpy(p, &v, sizeof(v));
    p += sizeof(v);
}

inline void put_i16(uint8_t*& p, int16_t v) {
    std::memcpy(p, &v, sizeof(v));
    p += sizeof(v);
}

inline void put_u32(uint8_t*& p, uint32_t v) {
    std::memcpy(p, &v, sizeof(v));
    p += sizeof(v);
}

inline void put_i32(uint8_t*& p, int32_t v) {
    std::memcpy(p, &v, sizeof(v));
    p += sizeof(v);
}

inline uint8_t dir_mask(int act_id) {
    switch (act_id) {
        case 1: return kBtnUp;
        case 2: return kBtnDown;
        case 3: return kBtnLeft;
        case 4: return kBtnRight;
        case 5: return kBtnUp | kBtnLeft;
        case 6: return kBtnUp | kBtnRight;
        case 7: return kBtnDown | kBtnLeft;
        case 8: return kBtnDown | kBtnRight;
        default: return 0;
    }
}

}  // namespace

SnapshotCache::SnapshotCache(std::shared_ptr<RomSet> roms, std::string state_dir)
    : roms_(std::move(roms)), state_dir_(std::move(state_dir)) {}

std::string SnapshotCache::find_file(const std::string& slot, const std::string& ext) const {
    namespace fs = std::filesystem;
    const fs::path base(state_dir_);
    const fs::path p1 = base / (slot + ext);
    if (fs::is_regular_file(p1)) {
        return p1.string();
    }
    const fs::path p2 = base / "orleg2_104cn" / (slot + ext);
    if (fs::is_regular_file(p2)) {
        return p2.string();
    }
    return {};
}

std::string SnapshotCache::save_path(const std::string& slot) const {
    namespace fs = std::filesystem;
    const fs::path base(state_dir_);
    const fs::path sub = base / "orleg2_104cn";
    if (fs::is_directory(sub)) {
        return (sub / (slot + ".pgm2snap")).string();
    }
    fs::create_directories(base);
    return (base / (slot + ".pgm2snap")).string();
}

std::shared_ptr<const Pgm2MachineState> SnapshotCache::get_or_load(const std::string& slot) {
    {
        std::lock_guard<std::mutex> lock(mutex_);
        auto it = cache_.find(slot);
        if (it != cache_.end()) {
            return it->second;
        }
    }

    auto st = std::make_shared<Pgm2MachineState>();
    const std::string snap_path = find_file(slot, ".pgm2snap");
    if (!snap_path.empty()) {
        load_native_snapshot(snap_path, *roms_, *st);
    } else {
        const std::string sta_path = find_file(slot, ".sta");
        if (sta_path.empty()) {
            throw std::runtime_error("state slot not found in " + state_dir_ + ": " + slot);
        }
        load_mame_sta(sta_path, *roms_, *st);
    }

    std::lock_guard<std::mutex> lock(mutex_);
    auto [it, inserted] = cache_.emplace(slot, std::move(st));
    return it->second;
}

void SnapshotCache::put(const std::string& slot, const Pgm2MachineState& state, bool persist_to_disk) {
    auto copy = std::make_shared<Pgm2MachineState>(state);
    if (persist_to_disk) {
        namespace fs = std::filesystem;
        const std::string dst = save_path(slot);
        const std::string tmp = dst + ".tmp";
        save_native_snapshot(tmp, *copy);
        fs::rename(tmp, dst);
    }
    std::lock_guard<std::mutex> lock(mutex_);
    cache_[slot] = std::move(copy);
}

void SnapshotCache::evict(const std::string& slot) {
    std::lock_guard<std::mutex> lock(mutex_);
    cache_.erase(slot);
}

void Orleg2Bridge::evict_slot(const std::string& slot) {
    cache_->evict(slot);
}

Orleg2Bridge::Orleg2Bridge(
    std::shared_ptr<RomSet> roms,
    std::shared_ptr<SnapshotCache> cache,
    bool create_own_runtime
)
    : roms_(std::move(roms)), machine_(roms_, create_own_runtime), cache_(std::move(cache)) {}

void Orleg2Bridge::set_vision_enabled(bool enabled) {
    if (enabled) {
        ensure_gfx_loaded(*roms_);
        if (!renderer_) {
            renderer_ = std::make_unique<Pgm2VideoRenderer>();
        }
        vision_enabled_ = true;
    } else {
        vision_enabled_ = false;
    }
}

void Orleg2Bridge::latch_sprite_next() {
    const auto& st = machine_.state();
    std::memcpy(sprite_latch_next_.sp_videoram.data(), st.sp_videoram.data(), kSpVramSize);
    std::memcpy(sprite_latch_next_.sp_zoom.data(), st.sp_zoom.data(), kSpZoomSize);
    sprite_latch_next_.real_sprite_key = st.real_sprite_key;
    sprite_latch_next_.valid = true;
}

void Orleg2Bridge::latch_display() {
    const auto& st = machine_.state();
    display_latch_.sprites = sprite_latch_next_;
    std::memcpy(display_latch_.bg_videoram.data(), st.bg_videoram.data(), kBgVramSize);
    std::memcpy(display_latch_.fg_videoram.data(), st.fg_videoram.data(), kFgVramSize);
    std::memcpy(display_latch_.sp_palette.data(), st.sp_palette.data(), kSpPaletteSize);
    std::memcpy(display_latch_.bg_palette.data(), st.bg_palette.data(), kBgPaletteSize);
    std::memcpy(display_latch_.tx_palette.data(), st.tx_palette.data(), kTxPaletteSize);
    std::memcpy(display_latch_.lineram.data(), st.lineram.data(), kLineRamSize);
    display_latch_.bgscroll = st.bgscroll;
    display_latch_.fgscroll = st.fgscroll;
    display_latch_.valid = true;
}

void Orleg2Bridge::render_vision_56x112(uint8_t out_rgb_chw[kVisionRgbBytes]) {
    if (!vision_enabled_) {
        set_vision_enabled(true);
    }
    renderer_->render_vision_rgb_56x112(*roms_, machine_.state(), &display_latch_, out_rgb_chw);
}

void Orleg2Bridge::render_bgra_448x224(uint8_t out_bgra[kFbBytes]) {
    if (!vision_enabled_) {
        set_vision_enabled(true);
    }
    renderer_->render_bgra(*roms_, machine_.state(), &display_latch_, out_bgra);
}

uint8_t Orleg2Bridge::ram_u8(uint32_t off) const {
    return machine_.state().mainram[off];
}

uint16_t Orleg2Bridge::ram_u16(uint32_t off) const {
    uint16_t v = 0;
    std::memcpy(&v, machine_.state().mainram.data() + off, sizeof(v));
    return v;
}

int16_t Orleg2Bridge::ram_i16(uint32_t off) const {
    int16_t v = 0;
    std::memcpy(&v, machine_.state().mainram.data() + off, sizeof(v));
    return v;
}

uint32_t Orleg2Bridge::ram_u32(uint32_t off) const {
    uint32_t v = 0;
    std::memcpy(&v, machine_.state().mainram.data() + off, sizeof(v));
    return v;
}

void Orleg2Bridge::ram_write_i16(uint32_t off, int16_t val) {
    std::memcpy(machine_.state().mainram.data() + off, &val, sizeof(val));
}

void Orleg2Bridge::ram_write_u16(uint32_t off, uint16_t val) {
    std::memcpy(machine_.state().mainram.data() + off, &val, sizeof(val));
}

void Orleg2Bridge::append_236a(std::vector<MacroStep>& list, uint8_t fwd) {
    list.push_back({1, 0, 0, WaitKind::None});
    list.push_back({3, 0, kBtnDown, WaitKind::None});
    list.push_back({3, 0, static_cast<uint8_t>(kBtnDown | fwd), WaitKind::None});
    list.push_back({3, 0, fwd, WaitKind::None});
    list.push_back({3, 0, static_cast<uint8_t>(fwd | kBtnA), WaitKind::None});
}

void Orleg2Bridge::append_28a(std::vector<MacroStep>& list) {
    // Hardware-verified in orleg2_104cn: triggers 8-hit invul 与天之伞 (42 dmg)
    list.push_back({1, 0, 0, WaitKind::None});
    list.push_back({2, 0, kBtnDown, WaitKind::None});
    list.push_back({1, 0, 0, WaitKind::None});
    list.push_back({2, 0, kBtnUp, WaitKind::None});
    list.push_back({3, 0, static_cast<uint8_t>(kBtnUp | kBtnA), WaitKind::None});
}

void Orleg2Bridge::append_66a(std::vector<MacroStep>& list, uint8_t fwd) {
    list.push_back({1, 0, 0, WaitKind::None});
    list.push_back({3, 0, fwd, WaitKind::None});
    list.push_back({3, 0, 0, WaitKind::None});
    list.push_back({7, 0, fwd, WaitKind::None});
    list.push_back({3, 0, static_cast<uint8_t>(fwd | kBtnA), WaitKind::None});
}

void Orleg2Bridge::append_aaaa(std::vector<MacroStep>& list, int hits, int gap) {
    for (int i = 1; i <= hits; ++i) {
        list.push_back({2, 0, kBtnA, WaitKind::None});
        if (i < hits) {
            list.push_back({gap, 0, 0, WaitKind::None});
        }
    }
}

void Orleg2Bridge::append_clean_aaa(std::vector<MacroStep>& list, int hits, int gap) {
    // 5 neutral frames clear prior fwd/GUARD direction buffer even mid-NORM_A so A never misfires 6A carrot (0x1023e868)
    list.push_back({5, 0, 0, WaitKind::None});
    append_aaaa(list, hits, gap);
}

std::pair<std::vector<Orleg2Bridge::MacroStep>, bool> Orleg2Bridge::build_macro(
    int act_id, uint16_t cid, int facing, bool airborne, bool special_sealed,
    uint16_t p1_act_state
) {
    const uint8_t fwd = (facing == 1) ? kBtnRight : kBtnLeft;
    const uint8_t back = (facing == 1) ? kBtnLeft : kBtnRight;
    const bool is_ce = (cid == 7u);
    std::vector<MacroStep> list;

    switch (act_id) {
        case 17:  // SP_236A
            append_236a(list, fwd);
            return {std::move(list), false};
        case 18:  // SP_28A
            append_28a(list);
            return {std::move(list), false};
        case 19:  // SP_66A_OR_DIVE
            if (airborne) {
                list.push_back({1, 0, 0, WaitKind::None});
                list.push_back({4, 0, static_cast<uint8_t>(kBtnDown | kBtnA), WaitKind::None});
                list.push_back({6, 0, 0, WaitKind::None});
                list.push_back({3, 0, kBtnA, WaitKind::None});
            } else {
                append_66a(list, fwd);
            }
            return {std::move(list), false};
        case 20:  // SP_6A
            list.push_back({1, 0, 0, WaitKind::None});
            list.push_back({4, 0, static_cast<uint8_t>(fwd | kBtnA), WaitKind::None});
            return {std::move(list), false};
        case 21:  // SP_2B
            list.push_back({1, 0, 0, WaitKind::None});
            list.push_back({4, 0, static_cast<uint8_t>(kBtnDown | kBtnB), WaitKind::None});
            return {std::move(list), false};
        case 22:  // ESCAPE_AB
            list.push_back({4, 0, static_cast<uint8_t>(kBtnA | kBtnB), WaitKind::None});
            return {std::move(list), false};
        case 23:  // BURST_OR_CHARGE
            list.push_back({5, 0, static_cast<uint8_t>(kBtnA | kBtnB | kBtnC), WaitKind::None});
            return {std::move(list), false};
        case 24:  // COMBO_SAFE (Cancelable)
            if (is_ce) {
                append_clean_aaa(list, 3, 8);
                if (!special_sealed) {
                    list.push_back({5, 0, 0, WaitKind::None});
                    append_236a(list, fwd);
                } else {
                    list.push_back({8, 0, 0, WaitKind::None});
                    list.push_back({2, 0, kBtnA, WaitKind::None});
                }
            } else {
                list.push_back({1, 0, 0, WaitKind::None});
                append_aaaa(list, 4, 5);
                if (!special_sealed) {
                    list.push_back({5, 0, 0, WaitKind::None});
                    append_236a(list, fwd);
                }
            }
            return {std::move(list), true};
        case 25:  // COMBO_BURST (Cancelable)
            if (is_ce) {
                append_clean_aaa(list, 3, 8);
                if (!special_sealed) {
                    list.push_back({5, 0, 0, WaitKind::None});
                    append_28a(list);
                    list.push_back({26, 0, 0, WaitKind::None});
                    append_28a(list);
                } else {
                    list.push_back({8, 0, 0, WaitKind::None});
                    list.push_back({2, 0, kBtnA, WaitKind::None});
                }
            } else {
                list.push_back({1, 0, 0, WaitKind::None});
                append_aaaa(list, 4, 5);
                if (!special_sealed) {
                    list.push_back({5, 0, 0, WaitKind::None});
                    append_28a(list);
                    list.push_back({12, 0, 0, WaitKind::None});
                    list.push_back({0, 32, 0, WaitKind::AnimEqWukongIdle});
                    list.push_back({4, 0, static_cast<uint8_t>(fwd | kBtnB), WaitKind::None});
                    list.push_back({0, 16, fwd, WaitKind::ZLeMinus35});
                    append_236a(list, fwd);
                }
            }
            return {std::move(list), true};
        case 26:  // COMBO_EXT (Cancelable)
            if (is_ce) {
                append_clean_aaa(list, 3, 8);
                if (!special_sealed) {
                    list.push_back({5, 0, 0, WaitKind::None});
                    append_28a(list);
                    list.push_back({26, 0, 0, WaitKind::None});
                    append_236a(list, fwd);
                } else {
                    list.push_back({8, 0, 0, WaitKind::None});
                    list.push_back({2, 0, kBtnA, WaitKind::None});
                }
            } else {
                list.push_back({1, 0, 0, WaitKind::None});
                append_aaaa(list, 3, 5);
                list.push_back({16, 0, 0, WaitKind::None});
                append_aaaa(list, 4, 5);
                if (!special_sealed) {
                    list.push_back({5, 0, 0, WaitKind::None});
                    append_236a(list, fwd);
                }
            }
            return {std::move(list), true};
        case 27:  // GUARD_RIGHT_C
        case 28: {  // GUARD_LEFT_C
            const uint8_t dir = (act_id == 27) ? kBtnRight : kBtnLeft;
            list.push_back({2, 0, 0, WaitKind::None});
            list.push_back({14, 0, static_cast<uint8_t>(dir | kBtnC), WaitKind::None});
            return {std::move(list), true};
        }
        case 29:  // SP_82A
            list.push_back({1, 0, 0, WaitKind::None});
            list.push_back({2, 0, kBtnUp, WaitKind::None});
            list.push_back({1, 0, 0, WaitKind::None});
            list.push_back({2, 0, kBtnDown, WaitKind::None});
            list.push_back({3, 0, static_cast<uint8_t>(kBtnDown | kBtnA), WaitKind::None});
            return {std::move(list), false};
        case 30:  // RABBIT_46B
            list.push_back({1, 0, 0, WaitKind::None});
            list.push_back({3, 0, back, WaitKind::None});
            list.push_back({1, 0, 0, WaitKind::None});
            list.push_back({3, 0, fwd, WaitKind::None});
            list.push_back({4, 0, kBtnB, WaitKind::None});
            return {std::move(list), false};
        case 31:  // RABBIT_236B
            list.push_back({1, 0, 0, WaitKind::None});
            list.push_back({3, 0, kBtnDown, WaitKind::None});
            list.push_back({3, 0, static_cast<uint8_t>(kBtnDown | fwd), WaitKind::None});
            list.push_back({3, 0, fwd, WaitKind::None});
            list.push_back({4, 0, kBtnB, WaitKind::None});
            return {std::move(list), false};
        case 32:  // SHENXING_FWD (zero-Y-drift state-aware universal trigger)
            if (p1_act_state == 4u || p1_act_state == 12u || p1_act_state == 41u || p1_act_state == 29u) {
                list.push_back({1, 0, kBtnUp, WaitKind::None});
                list.push_back({1, 0, kBtnDown, WaitKind::None});
                list.push_back({1, 0, 0, WaitKind::None});
                list.push_back({3, 0, static_cast<uint8_t>(fwd | kBtnB), WaitKind::None});
            } else {
                list.push_back({2, 0, 0, WaitKind::None});
                list.push_back({3, 0, static_cast<uint8_t>(fwd | kBtnB), WaitKind::None});
            }
            return {std::move(list), false};
        case 33:  // SHENXING_BACK
            list.push_back({1, 0, 0, WaitKind::None});
            list.push_back({2, 0, back, WaitKind::None});
            list.push_back({4, 0, static_cast<uint8_t>(back | kBtnB), WaitKind::None});
            return {std::move(list), false};
        case 34:  // SUPER_236AB
            list.push_back({1, 0, 0, WaitKind::None});
            list.push_back({3, 0, kBtnDown, WaitKind::None});
            list.push_back({3, 0, static_cast<uint8_t>(kBtnDown | fwd), WaitKind::None});
            list.push_back({3, 0, fwd, WaitKind::None});
            list.push_back({4, 0, static_cast<uint8_t>(kBtnA | kBtnB), WaitKind::None});
            return {std::move(list), false};
        case 38:  // COMBO_MELEE_BEAT (Cancelable, 5+2+8+2+8+2=27f -> finishes on f27 so m_active==0 at step 7 end)
            append_clean_aaa(list, 3, 8);
            return {std::move(list), true};
        default:
            return {{}, false};
    }
}

void Orleg2Bridge::reset_proj_velocity_tracker() {
    proj_last_x_.fill(0);
    proj_vx_sgn_.fill(0);
    proj_still_f_.fill(0);
    proj_active_.fill(0);
}

void Orleg2Bridge::update_proj_velocity_tracker() {
    for (int k = 0; k < kProjScanCnt; ++k) {
        const uint32_t pap_addr = kProjSlot0 + static_cast<uint32_t>(k) * kProjStride;
        const uint16_t flg20 = ram_u16(pap_addr - 0x20u);
        const uint32_t owner = (flg20 != 0u) ? ram_u32(pap_addr + 0x54u) : 0u;
        if (flg20 != 0u &&
            ram_u16(pap_addr - 0x1Eu) == static_cast<uint16_t>(k) &&
            owner >= kOwnerEnmMin && owner < kOwnerEnmMax) {
            const int16_t px = ram_i16(pap_addr - 0x0Cu);
            if (proj_active_[k] != 0u &&
                std::abs(static_cast<int32_t>(px) - static_cast<int32_t>(proj_last_x_[k])) <= 120) {
                if (px > proj_last_x_[k]) {
                    proj_vx_sgn_[k] = 1;
                    proj_still_f_[k] = 0u;
                } else if (px < proj_last_x_[k]) {
                    proj_vx_sgn_[k] = -1;
                    proj_still_f_[k] = 0u;
                } else if (proj_still_f_[k] < 255u && ++proj_still_f_[k] >= 4u) {
                    proj_vx_sgn_[k] = 0;
                }
            } else {
                proj_vx_sgn_[k] = 0;
                proj_still_f_[k] = 0u;
            }
            proj_last_x_[k] = px;
            proj_active_[k] = 1u;
        } else {
            proj_active_[k] = 0u;
            proj_vx_sgn_[k] = 0;
            proj_still_f_[k] = 0u;
        }
    }
}

uint8_t Orleg2Bridge::find_guard_dir(uint8_t fallback_fwd) const {
    const int32_t cam_x = ram_i16(kRamCamX);
    const int32_t wx = ram_i16(kRamWorldX);
    const int32_t ly = ram_i16(kRamLaneY);
    bool has_atk = false;
    int64_t best_atk_d2 = 0;
    int32_t best_atk_ex = wx;
    bool has_close = false;
    int64_t best_close_d2 = 0;
    int32_t best_close_ex = wx;
    bool has_boss = false;
    int64_t best_boss_d2 = 0;
    int32_t best_boss_ex = wx;
    bool has_enm = false;
    int64_t best_enm_d2 = 0;
    int32_t best_enm_ex = wx;

    for (int k = 0; k < kEnemySlots; ++k) {
        const uint32_t ap = kEnemySlot0 + static_cast<uint32_t>(k) * kEnemyStride;
        const int16_t ehp = ram_i16(ap + 0x44u);
        const uint16_t est = ram_u16(ap + 0xA2u);
        if ((est != 1u && est != 2u) || ehp <= 0 || ehp > 5000) {
            continue;
        }
        const int32_t ex = ram_i16(ap - 0x0Cu);
        const int32_t ey = ram_i16(ap - 0x0Au);
        const int64_t dx = static_cast<int64_t>(ex) - wx;
        const int64_t dy = static_cast<int64_t>(ey) - ly;
        const int64_t adx = std::abs(dx);
        const int64_t ady = std::abs(dy);
        const int64_t d2 = dx * dx + 4 * dy * dy;
        const bool atk = (ram_u16(ap + 0x64u) != 0u);
        if (atk && adx <= 160 && ady <= 44) {
            if (!has_atk || d2 < best_atk_d2) {
                has_atk = true;
                best_atk_d2 = d2;
                best_atk_ex = ex;
            }
        }
        if (adx <= 110 && ady <= 36) {
            if (!has_close || d2 < best_close_d2) {
                has_close = true;
                best_close_d2 = d2;
                best_close_ex = ex;
            }
        }
        if (ehp >= 300 && adx <= 360) {
            if (!has_boss || d2 < best_boss_d2) {
                has_boss = true;
                best_boss_d2 = d2;
                best_boss_ex = ex;
            }
        }
        if (!has_enm || d2 < best_enm_d2) {
            has_enm = true;
            best_enm_d2 = d2;
            best_enm_ex = ex;
        }
    }

    auto dir_toward = [&](int32_t tx) -> uint8_t {
        if (tx > wx + 4) {
            return kBtnRight;
        }
        if (tx < wx - 4) {
            return kBtnLeft;
        }
        if (has_boss && std::abs(best_boss_ex - wx) > 4) {
            return (best_boss_ex > wx) ? kBtnRight : kBtnLeft;
        }
        if (has_enm && std::abs(best_enm_ex - wx) > 4) {
            return (best_enm_ex > wx) ? kBtnRight : kBtnLeft;
        }
        return ((cam_x + 224) >= wx) ? kBtnRight : kBtnLeft;
    };

    bool has_app_proj = false;
    int64_t best_app_proj_d2 = 0;
    int32_t best_app_proj_px = wx;
    bool has_close_proj = false;
    int64_t best_close_proj_d2 = 0;
    int32_t best_close_proj_px = wx;
    bool has_proj = false;
    int64_t best_proj_d2 = 0;
    int32_t best_proj_px = wx;
    for (int k = 0; k < kProjScanCnt; ++k) {
        const uint32_t pap_addr = kProjSlot0 + static_cast<uint32_t>(k) * kProjStride;
        const uint16_t flg20 = ram_u16(pap_addr - 0x20u);
        if (flg20 == 0u) {
            continue;
        }
        const uint32_t owner = ram_u32(pap_addr + 0x54u);
        if (owner >= kOwnerEnmMin && owner < kOwnerEnmMax &&
            ram_u16(pap_addr - 0x1Eu) == static_cast<uint16_t>(k)) {
            const int32_t px = ram_i16(pap_addr - 0x0Cu);
            const int32_t py = ram_i16(pap_addr - 0x0Au);
            const int64_t dx = static_cast<int64_t>(px) - wx;
            const int64_t dy = static_cast<int64_t>(py) - ly;
            const int64_t adx = std::abs(dx);
            const int64_t ady = std::abs(dy);
            const int64_t d2 = dx * dx + 4 * dy * dy;
            const bool approaching = (proj_active_[k] != 0u) &&
                                     ((dx > 0 && proj_vx_sgn_[k] < 0) || (dx < 0 && proj_vx_sgn_[k] > 0));
            if (approaching && adx <= 260 && ady <= 44) {
                if (!has_app_proj || d2 < best_app_proj_d2) {
                    has_app_proj = true;
                    best_app_proj_d2 = d2;
                    best_app_proj_px = px;
                }
            }
            if (adx <= 56 && ady <= 36) {
                if (!has_close_proj || d2 < best_close_proj_d2) {
                    has_close_proj = true;
                    best_close_proj_d2 = d2;
                    best_close_proj_px = px;
                }
            }
            if (!has_proj || d2 < best_proj_d2) {
                has_proj = true;
                best_proj_d2 = d2;
                best_proj_px = px;
            }
        }
    }
    if (has_atk) {
        return dir_toward(best_atk_ex);
    }
    if (has_app_proj) {
        return dir_toward(best_app_proj_px);
    }
    if (has_close) {
        return dir_toward(best_close_ex);
    }
    if (has_close_proj) {
        return dir_toward(best_close_proj_px);
    }
    if (has_boss) {
        return dir_toward(best_boss_ex);
    }
    if (has_enm) {
        return dir_toward(best_enm_ex);
    }
    if (has_proj) {
        return dir_toward(best_proj_px);
    }
    return fallback_fwd;
}

void Orleg2Bridge::apply_and_step_frame(uint8_t next_mask, bool next_start1, Pgm2JitRuntime* runtime) {
    // Match MAME 0.264 frame_notifier + ioport_field::set_value() 1-frame input latch latency.
    update_proj_velocity_tracker();
    machine_.set_p1_input(latched_p1_mask_, latched_start1_, false);
    latched_p1_mask_ = next_mask;
    latched_start1_ = next_start1;
    if (runtime) {
        machine_.step_frame(*runtime);
    } else {
        machine_.step_frame();
    }
    ++emu_frame_;
}

void Orleg2Bridge::step_one_frame_action(uint8_t act_id, int sub_idx, Pgm2JitRuntime* runtime) {
    const uint16_t st = ram_u16(kRamState);
    const uint32_t tick = ram_u32(kRamTick);
    const bool active = (st == 1u || st == 2u) && tick > 0u;

    if (!active) {
        runner_.reset();
        seamless_mode_ = 0u;
        seamless_phase_ = 0;
        seamless_hold_rem_ = 0;
        ++cutscene_f_;
        const bool pulse = (cutscene_f_ % 24u) < 3u;
        apply_and_step_frame(pulse ? kBtnA : 0u, pulse, runtime);
        return;
    }
    cutscene_f_ = 0u;

    const uint16_t fraw = ram_u16(kRamFacing);
    const int facing = (fraw == 1u) ? -1 : 1;
    const uint8_t fwd_m = (facing == 1) ? kBtnRight : kBtnLeft;
    const uint8_t back_m = (facing == 1) ? kBtnLeft : kBtnRight;
    std::optional<int16_t> z;
    std::optional<uint32_t> anim;
    uint16_t cid = cached_cid_.value_or(0u);
    bool have_cid = cached_cid_.has_value();

    if (sub_idx == 1) {
        if (act_id == 35u || act_id == 36u || act_id == 37u) {
            if (runner_.has_value() && runner_->cancelable) {
                runner_.reset();
            }
            if (!runner_.has_value()) {
                if (seamless_mode_ != act_id) {
                    seamless_mode_ = act_id;
                    if (act_id == 35u) {
                        const bool prev_dir_or_a_no_c = ((latched_p1_mask_ & (0x0Fu | kBtnA)) != 0u) && ((latched_p1_mask_ & kBtnC) == 0u);
                        seamless_phase_ = prev_dir_or_a_no_c ? -2 : 0;
                    } else {
                        seamless_phase_ = 0;
                    }
                }
                seamless_hold_rem_ = 10;
            }
        } else if (act_id != 0u) {
            seamless_mode_ = 0u;
            seamless_phase_ = 0;
            seamless_hold_rem_ = 0;
        }

        if (act_id == 22u) {
            if (!have_cid) {
                cid = ram_u16(kRamCharId);
                cached_cid_ = cid;
                have_cid = true;
            }
            z = ram_i16(kRamHeightZ);
            auto [steps, canc] = build_macro(22, cid, facing, (st == 2u || *z < -4), false);
            runner_ = MacroRunner{22, std::move(steps), 0, 0, canc, facing};
        } else if (runner_.has_value()) {
            if (runner_->cancelable && act_id != 0u && static_cast<int>(act_id) != runner_->id) {
                runner_.reset();
            }
        }

        if (!runner_.has_value() && ((act_id >= 17u && act_id <= 34u) || act_id == 38u)) {
            if (!have_cid) {
                cid = ram_u16(kRamCharId);
                cached_cid_ = cid;
                have_cid = true;
            }
            if (!z.has_value()) {
                z = ram_i16(kRamHeightZ);
            }
            const bool special_sealed = (ram_u16(kRamIllusion) != 0u && ram_u16(kRamIlluElem) == 2u);
            const uint16_t p1a = (act_id == 32u) ? ram_u16(kRamP1ActSt) : 0u;
            auto [steps, canc] = build_macro(act_id, cid, facing, (st == 2u || *z < -4), special_sealed, p1a);
            if (!steps.empty()) {
                runner_ = MacroRunner{act_id, std::move(steps), 0, 0, canc, facing};
            }
        }
    }

    if (runner_.has_value()) {
        if (runner_->idx >= runner_->steps.size()) {
            runner_.reset();
        } else {
            MacroStep* step = &runner_->steps[runner_->idx];
            ++runner_->frame;
            bool advance = false;
            if (step->wait_kind != WaitKind::None) {
                if (!z.has_value()) {
                    z = ram_i16(kRamHeightZ);
                }
                if (!anim.has_value()) {
                    anim = ram_u32(kRamAnim);
                }
                bool cond = false;
                if (step->wait_kind == WaitKind::AnimEqWukongIdle) {
                    cond = (*anim == kWukongIdle);
                } else if (step->wait_kind == WaitKind::ZLeMinus35) {
                    cond = (*z <= -35);
                }
                if (cond || runner_->frame >= step->max_frames) {
                    advance = true;
                }
            } else if (runner_->frame > step->frames) {
                advance = true;
            }

            if (advance) {
                ++runner_->idx;
                runner_->frame = 1;
                if (runner_->idx >= runner_->steps.size()) {
                    step = nullptr;
                } else {
                    step = &runner_->steps[runner_->idx];
                }
            }

            if (step == nullptr) {
                runner_.reset();
            } else {
                apply_and_step_frame(step->mask, false, runtime);
                return;
            }
        }
    }

    if (!runner_.has_value() && seamless_mode_ != 0u && seamless_hold_rem_ > 0) {
        --seamless_hold_rem_;
        if (seamless_mode_ == 35u) {
            const uint8_t g_dir = find_guard_dir(fwd_m);
            const uint16_t p1a = ram_u16(kRamP1ActSt);
            const uint16_t want_f = (g_dir == kBtnRight) ? 0u : 1u;
            uint8_t mask = 0u;
            if (seamless_phase_ < 0) {
                ++seamless_phase_;
                mask = 0u;
            } else if ((p1a == 41u || p1a == 29u) && fraw == want_f) {
                seamless_phase_ = 0;
                mask = 0u;  // Tap-Wait-Rearm: keeps dir latch clear for 3f instant rearm after 29f umbrella timeout
            } else if (seamless_phase_ >= 4) {
                seamless_phase_ = -1;
                mask = 0u;
            } else {
                ++seamless_phase_;
                mask = static_cast<uint8_t>(g_dir | kBtnC);
            }
            if (seamless_hold_rem_ <= 0) {
                seamless_mode_ = 0u;
                seamless_phase_ = 0;
            }
            apply_and_step_frame(mask, false, runtime);
            return;
        } else {
            const uint8_t s_dir = (seamless_mode_ == 36u) ? kBtnRight : kBtnLeft;
            const uint16_t want_f = (seamless_mode_ == 36u) ? 0u : 1u;
            const uint16_t p1a = ram_u16(kRamP1ActSt);
            uint8_t mask = 0u;
            if (p1a == 12u && fraw == want_f) {
                seamless_phase_ = 4;
                mask = s_dir;
            } else if (seamless_phase_ < 0) {
                ++seamless_phase_;
                mask = 0u;
            } else if (seamless_phase_ == 0 && (p1a == 1u || (p1a == 12u && fraw != want_f))) {
                mask = 0u;
            } else {
                mask = (seamless_phase_ == 2 || seamless_phase_ == 3) ? 0u : s_dir;
                if (seamless_phase_ < 1000) {
                    ++seamless_phase_;
                }
                if (seamless_phase_ >= 8 && p1a == 4u) {
                    seamless_phase_ = -2;
                }
            }
            if (seamless_hold_rem_ <= 0) {
                seamless_mode_ = 0u;
                seamless_phase_ = 0;
            }
            apply_and_step_frame(mask, false, runtime);
            return;
        }
    }

    uint8_t mask = 0;
    if (act_id == 0u) {
        mask = 0;
    } else if (act_id >= 1u && act_id <= 8u) {
        mask = dir_mask(act_id);
    } else if (act_id == 9u || act_id == 14u) {
        mask = (sub_idx <= 2) ? kBtnA : 0;
    } else if (act_id == 10u) {
        mask = (sub_idx <= 3) ? static_cast<uint8_t>(fwd_m | kBtnA) : fwd_m;
    } else if (act_id == 11u) {
        mask = (sub_idx <= 2) ? kBtnB : 0;
    } else if (act_id == 12u) {
        mask = (sub_idx <= 2) ? static_cast<uint8_t>(fwd_m | kBtnB) : fwd_m;
    } else if (act_id == 13u) {
        mask = (sub_idx <= 2) ? static_cast<uint8_t>(back_m | kBtnB) : back_m;
    } else if (act_id == 15u) {
        mask = (sub_idx <= 2) ? kBtnC : 0;
    } else if (act_id == 16u) {
        mask = (sub_idx <= 3) ? kBtnD : 0;
    } else if (act_id == 39u) {
        mask = (sub_idx == 4) ? kBtnA : 0;
    }
    apply_and_step_frame(mask, false, runtime);
}

void Orleg2Bridge::step_one_frame_raw(uint8_t bitmask, Pgm2JitRuntime* runtime) {
    seamless_mode_ = 0u;
    seamless_phase_ = 0;
    seamless_hold_rem_ = 0;
    const uint16_t st = ram_u16(kRamState);
    const uint32_t tick = ram_u32(kRamTick);
    const bool active = (st == 1u || st == 2u) && tick > 0u;
    if (!active) {
        runner_.reset();
        ++cutscene_f_;
        const bool pulse = (cutscene_f_ % 24u) < 3u;
        apply_and_step_frame(pulse ? kBtnA : 0u, pulse, runtime);
        return;
    }
    cutscene_f_ = 0u;
    apply_and_step_frame(bitmask, false, runtime);
}

void Orleg2Bridge::pack_obs(uint8_t out_obs[kObsPacketBytes]) const {
    std::memset(out_obs, 0, kObsPacketBytes);
    uint8_t* p = out_obs;

    const uint32_t tick       = ram_u32(kRamTick);
    const int32_t  world_x    = ram_i16(kRamWorldX);
    const int32_t  cam_x      = ram_i16(kRamCamX);
    const int16_t  scr_x      = static_cast<int16_t>(world_x - cam_x);
    const int32_t  lane_y     = ram_i16(kRamLaneY);
    const int32_t  height_z   = ram_i16(kRamHeightZ);
    const uint32_t anim       = ram_u32(kRamAnim);
    const int16_t  hp         = ram_i16(kRamHp);
    const int16_t  max_hp     = static_cast<int16_t>(ram_u8(kRamMaxHp));
    const uint16_t facing     = ram_u16(kRamFacing);
    const uint16_t state      = ram_u16(kRamState);
    const uint16_t cid        = ram_u16(kRamCharId);
    cached_cid_               = cid;
    const uint16_t mp_bar     = static_cast<uint16_t>(ram_u8(kRamMpBar));
    const uint16_t mp_orbs    = ram_u16(kRamMpOrbs);
    const uint16_t lives      = ram_u16(kRamLives);
    const uint16_t gold       = ram_u16(kRamGold);
    const uint8_t  stage_id   = static_cast<uint8_t>(ram_u16(kRamStageId) & 0xFFu);
    const uint8_t  substage   = static_cast<uint8_t>(ram_u16(kRamSubstage) & 0xFFu);
    const uint8_t  illu_on    = (ram_u16(kRamIllusion) != 0u) ? 1u : 0u;
    const uint8_t  illu_elem  = (illu_on == 1u) ? static_cast<uint8_t>(ram_u16(kRamIlluElem) & 0x07u) : 0u;
    const uint8_t  illu_flag  = static_cast<uint8_t>(illu_on | (illu_elem << 1));
    const uint8_t  stg_timer  = ram_u8(kRamTimer);
    const uint16_t illu_timer = ram_u16(kRamIlluTimer);
    const uint16_t p1_act_st  = ram_u16(kRamP1ActSt);
    const uint8_t  item_cnt   = ram_u8(kRamItemCount);
    const uint8_t  item_id    = ram_u8(kRamItemId);
    const uint8_t  p1_level   = static_cast<uint8_t>(ram_u16(kRamLevel) & 0xFFu);
    const uint8_t  room_id    = static_cast<uint8_t>(ram_u16(kRamRoomId) & 0xFFu);
    const uint32_t score100   = ram_u32(kRamScore100);
    const uint32_t p1_burst   = ram_u16(kRamP1Burst);
    const uint32_t p1_invul   = (ram_u16(kRamP1Invul) != 0u) ? 1u : 0u;
    const uint32_t p1_kdwake  = (ram_u16(kRamP1KdWake) != 0u) ? 1u : 0u;
    const uint32_t p1_act_tmr = std::min<uint32_t>(255u, ram_u16(kRamP1ActTmr));
    const uint32_t p1_burst_pack =
        (p1_burst & 0xFFFFu) | (p1_invul << 16) | (p1_kdwake << 17) | (p1_act_tmr << 24);

    uint32_t m_flags = 0;
    if (runner_.has_value()) {
        const int rem_i = static_cast<int>(runner_->steps.size()) - static_cast<int>(runner_->idx);
        const uint32_t rem = static_cast<uint32_t>(std::max(0, rem_i));
        m_flags = 1u | (runner_->cancelable ? 2u : 0u) |
                  ((static_cast<uint32_t>(runner_->id) & 0xFFu) << 8) |
                  ((rem & 0xFFu) << 16);
    } else if (seamless_mode_ != 0u && seamless_hold_rem_ > 0) {
        m_flags = 1u | 2u |
                  ((static_cast<uint32_t>(seamless_mode_) & 0xFFu) << 8) |
                  ((static_cast<uint32_t>(seamless_hold_rem_) & 0xFFu) << 16);
    }

    // 72-byte header: <IIiiiiIhhhHHHHHHHIIBBBBHHBBBBI
    put_u32(p, emu_frame_);
    put_u32(p, tick);
    put_i32(p, world_x);
    put_i32(p, lane_y);
    put_i32(p, height_z);
    put_i32(p, cam_x);
    put_u32(p, anim);
    put_i16(p, hp);
    put_i16(p, max_hp);
    put_i16(p, scr_x);
    put_u16(p, gold);
    put_u16(p, facing);
    put_u16(p, state);
    put_u16(p, cid);
    put_u16(p, mp_bar);
    put_u16(p, mp_orbs);
    put_u16(p, lives);
    put_u32(p, p1_burst_pack);
    put_u32(p, m_flags);
    put_u8(p, stage_id);
    put_u8(p, substage);
    put_u8(p, illu_flag);
    put_u8(p, stg_timer);
    put_u16(p, illu_timer);
    put_u16(p, p1_act_st);
    put_u8(p, item_cnt);
    put_u8(p, item_id);
    put_u8(p, p1_level);
    put_u8(p, room_id);
    put_u32(p, score100);

    // 12 * 24-byte enemy slots: <hhhhhHHHHHI
    for (int k = 0; k < kEnemySlots; ++k) {
        const uint32_t ap = kEnemySlot0 + static_cast<uint32_t>(k) * kEnemyStride;
        const int16_t ehp = ram_i16(ap + 0x44u);
        const uint16_t est = ram_u16(ap + 0xA2u);
        if ((est != 1u && est != 2u) || ehp <= 0 || ehp > 5000) {
            if (ehp == 0 && est == 0u) {
                p += 24;  // already zeroed
            } else {
                put_i16(p, 0);
                put_i16(p, 0);
                put_i16(p, 0);
                put_i16(p, ehp);
                put_i16(p, 0);
                put_u16(p, 0);
                put_u16(p, est);
                put_u16(p, 0);
                put_u16(p, 0);
                put_u16(p, 0);
                put_u32(p, 0);
            }
        } else {
            const int16_t ex = ram_i16(ap - 0x0Cu);
            const int16_t ey = ram_i16(ap - 0x0Au);
            const int16_t ez = ram_i16(ap - 0x08u);
            const uint32_t eap = ram_u32(ap);
            const uint16_t eact = ram_u16(ap + 0x26u);
            const uint16_t efc = ram_u16(ap + 0xA0u);
            const uint16_t eph_raw = ram_u16(ap + 0xA4u) & 0x03u;
            const uint16_t einvul = (ram_u16(ap + 0x164u) != 0u) ? 4u : 0u;
            const uint16_t ekdwake = (ram_u16(ap + 0x6Eu) != 0u) ? 8u : 0u;
            const uint16_t eatk = (ram_u16(ap + 0x64u) != 0u) ? 16u : 0u;
            const uint16_t eatmr = static_cast<uint16_t>(std::min<uint32_t>(255u, ram_u16(ap + 0x18u)));
            const uint16_t eph = static_cast<uint16_t>(eph_raw | einvul | ekdwake | eatk | (eatmr << 8));
            const uint16_t esp = ram_u16(ap + 0xD8u);
            int16_t emhp = ram_i16(ap + 0x2AEu);
            if (emhp <= 0) {
                emhp = ehp;
            }
            put_i16(p, ex);
            put_i16(p, ey);
            put_i16(p, ez);
            put_i16(p, ehp);
            put_i16(p, emhp);
            put_u16(p, efc);
            put_u16(p, est);
            put_u16(p, esp);
            put_u16(p, eact);
            put_u16(p, eph);
            put_u32(p, eap);
        }
    }

    // 8 * 16-byte projectile/trap slots: <hhhHHHI (single pass over all 32 slots also gathers P1 Jade Rabbit & crates)
    struct PickupEntry {
        int16_t x;
        int16_t y;
        int16_t z;
        uint8_t kind;
        uint8_t extra;
    };
    PickupEntry crates[16]{};
    int num_crates = 0;
    bool rabbit_alive = false;
    bool rabbit_ready = false;

    int proj_packed = 0;
    for (int k = 0; k < kProjScanCnt; ++k) {
        const uint32_t pap_addr = kProjSlot0 + static_cast<uint32_t>(k) * kProjStride;
        const uint16_t flg20 = ram_u16(pap_addr - 0x20u);
        if (flg20 != 0u && ram_u16(pap_addr - 0x1Eu) == static_cast<uint16_t>(k)) {
            const uint32_t owner = ram_u32(pap_addr + 0x54u);
            if (owner >= kOwnerEnmMin && owner < kOwnerEnmMax) {
                if (proj_packed < kProjWireCnt) {
                    const int16_t px = ram_i16(pap_addr - 0x0Cu);
                    const int16_t py = ram_i16(pap_addr - 0x0Au);
                    const int16_t pz = ram_i16(pap_addr - 0x08u);
                    const uint16_t pw = ram_u16(pap_addr - 0x10u);
                    const uint16_t ph = ram_u16(pap_addr - 0x0Eu);
                    const uint32_t pap = ram_u32(pap_addr);
                    const uint16_t pflg = static_cast<uint16_t>((k & 0x7Fu) | ((flg20 & 0x7Fu) << 8));
                    put_i16(p, px);
                    put_i16(p, py);
                    put_i16(p, pz);
                    put_u16(p, pw);
                    put_u16(p, ph);
                    put_u16(p, pflg);
                    put_u32(p, pap);
                    ++proj_packed;
                }
            } else if (owner == kOwnerP1) {
                if (ram_u16(pap_addr + 0x36u) == 2u) {
                    rabbit_alive = true;
                    if (ram_u16(pap_addr + 0x30u) == 0u) {
                        rabbit_ready = true;
                    }
                }
            } else if (owner == 0u) {
                const uint16_t f58 = ram_u16(pap_addr + 0x30u);
                const uint16_t f5e = ram_u16(pap_addr + 0x36u);
                const uint16_t f70 = ram_u16(pap_addr + 0x48u);
                const uint16_t fc0 = ram_u16(pap_addr + 0x98u);
                const uint16_t fc4 = ram_u16(pap_addr + 0x9Cu);
                const uint16_t fee = ram_u16(pap_addr + 0xC6u);
                if (f5e == 1u && f70 == 2u && fc0 == 1u && fc4 == 1u && fee >= 1u && fee <= 20u) {
                    if (num_crates < 16) {
                        crates[num_crates++] = {
                            ram_i16(pap_addr - 0x0Cu),
                            ram_i16(pap_addr - 0x0Au),
                            ram_i16(pap_addr - 0x08u),
                            5u,
                            static_cast<uint8_t>(fee & 0xFFu),
                        };
                    }
                } else if (f5e == 2u || (f58 == 3u && fc0 == 1u && fee == 0u)) {
                    if (proj_packed < kProjWireCnt) {
                        const int16_t px = ram_i16(pap_addr - 0x0Cu);
                        const int16_t py = ram_i16(pap_addr - 0x0Au);
                        const int16_t pz = ram_i16(pap_addr - 0x08u);
                        const uint16_t pw = ram_u16(pap_addr - 0x10u);
                        const uint16_t ph = ram_u16(pap_addr - 0x0Eu);
                        const uint32_t pap = ram_u32(pap_addr);
                        const uint16_t pflg = static_cast<uint16_t>((k & 0x7Fu) | ((flg20 & 0x7Fu) << 8) | 0x8000u);
                        put_i16(p, px);
                        put_i16(p, py);
                        put_i16(p, pz);
                        put_u16(p, pw);
                        put_u16(p, ph);
                        put_u16(p, pflg);
                        put_u32(p, pap);
                        ++proj_packed;
                    }
                }
            }
        }
    }

    // Pure-RAM v2.5 extension sub-header (32 bytes at offset 488): <hhhhhHHHHH12B
    p = out_obs + 488;
    const uint16_t rabbit_bag_flags = static_cast<uint16_t>(
        (rabbit_alive ? 1u : 0u) |
        (rabbit_ready ? 2u : 0u) |
        ((ram_u8(kRamItemMenuOpen) != 0u) ? 256u : 0u) |
        ((static_cast<uint16_t>(ram_u8(kRamItemWheelSt) & 0x03u)) << 9)
    );
    put_i16(p, ram_i16(kRamRoomMinX));
    put_i16(p, ram_i16(kRamRoomMaxX));
    put_i16(p, (illu_on == 0u) ? ram_i16(kRamWalkMinY) : ram_i16(kRamRoomMinY));
    put_i16(p, ram_i16(kRamRoomMaxY));
    put_i16(p, ram_i16(kRamMapWidth));
    put_u16(p, ram_u16(kRamScrollLocked));
    put_u16(p, ram_u16(kRamGoTimer));
    put_u16(p, ram_u16(kRamRabbitTimer));
    put_u16(p, rabbit_bag_flags);
    put_u16(p, ram_u16(kRamStageEvent));
    for (uint32_t i = 0; i < 4u; ++i) {
        const uint32_t base = kRamBagSlot0 + i * 10u;
        put_u8(p, ram_u8(base));
        put_u8(p, ram_u8(base + 1u));
        put_u8(p, ram_u8(base + 2u));
    }

    // 6 * 8-byte pickups/crates at offset 520: <hhhBB (priority: tier1 pickups -> crates -> gold)
    PickupEntry tier1[16]{};
    int num_t1 = 0;
    PickupEntry tier3[16]{};
    int num_t3 = 0;
    uint32_t visited[16]{};
    int num_visited = 0;
    uint32_t ptr = ram_u32(kRamPickupListHead);
    while (num_visited < 16 && ptr >= 0x2005E000u && ptr < 0x2005F000u && (ptr & 3u) == 0u) {
        bool seen = false;
        for (int vi = 0; vi < num_visited; ++vi) {
            if (visited[vi] == ptr) {
                seen = true;
                break;
            }
        }
        if (seen) {
            break;
        }
        visited[num_visited++] = ptr;
        const uint32_t off = ptr - 0x20000000u;
        const uint16_t st_f = ram_u16(off + 8u);
        const uint16_t ptype = ram_u16(off + 10u);
        const uint32_t eptr = ram_u32(off + 12u);
        if (st_f != 0u && eptr >= 0x2003F000u && eptr < 0x200546E0u && (eptr & 3u) == 0u) {
            const uint32_t eoff = eptr - 0x20000000u;
            const int16_t px = ram_i16(eoff + 0x1Cu);
            const int16_t py = ram_i16(eoff + 0x1Eu);
            const int16_t pz = ram_i16(eoff + 0x20u);
            if (px != 0 || py != 0) {
                const uint8_t kind = (ptype == 1u) ? 1u
                    : (ptype == 24u) ? 2u
                    : (ptype == 26u || ptype == 27u || ptype == 28u) ? 4u
                    : 3u;
                const PickupEntry entry{px, py, pz, kind, static_cast<uint8_t>(ptype & 0xFFu)};
                if (kind != 4u) {
                    if (num_t1 < 16) {
                        tier1[num_t1++] = entry;
                    }
                } else {
                    if (num_t3 < 16) {
                        tier3[num_t3++] = entry;
                    }
                }
            }
        }
        ptr = ram_u32(off + 4u);
    }

    int pk_packed = 0;
    auto emit_pickup = [&](const PickupEntry& e) {
        if (pk_packed >= kPickupWireCnt) {
            return;
        }
        put_i16(p, e.x);
        put_i16(p, e.y);
        put_i16(p, e.z);
        put_u8(p, e.kind);
        put_u8(p, e.extra);
        ++pk_packed;
    };
    for (int i = 0; i < num_t1 && pk_packed < kPickupWireCnt; ++i) {
        emit_pickup(tier1[i]);
    }
    for (int i = 0; i < num_crates && pk_packed < kPickupWireCnt; ++i) {
        emit_pickup(crates[i]);
    }
    for (int i = 0; i < num_t3 && pk_packed < kPickupWireCnt; ++i) {
        emit_pickup(tier3[i]);
    }
}

void Orleg2Bridge::load_state(
    const std::string& slot,
    int warmup_frames,
    uint8_t out_obs[kObsPacketBytes],
    Pgm2JitRuntime* runtime
) {
    auto snap = cache_->get_or_load(slot);
    runner_.reset();
    cutscene_f_ = 0u;
    seamless_mode_ = 0u;
    seamless_phase_ = 0;
    seamless_hold_rem_ = 0;
    cached_cid_.reset();
    latched_p1_mask_ = 0u;
    latched_start1_ = false;
    reset_proj_velocity_tracker();
    machine_.load_snapshot(*snap);
    machine_.set_p1_input(0u, false, false);

    // Post-load settle frames (1 frame when warmup==0, warmup+1 frames when warmup>0)
    const int settle = std::max(0, warmup_frames) + 1;
    sprite_latch_next_.valid = false;
    display_latch_.valid = false;
    for (int i = 0; i < settle; ++i) {
        if (vision_enabled_) {
            if (i == settle - 2) {
                latch_sprite_next();
            } else if (i == settle - 1) {
                latch_display();
                latch_sprite_next();
            }
        }
        machine_.set_p1_input(0u, false, false);
        if (runtime) {
            machine_.step_frame(*runtime);
        } else {
            machine_.step_frame();
        }
        ++emu_frame_;
    }
    pack_obs(out_obs);
}

void Orleg2Bridge::save_state(const std::string& slot, bool persist_to_disk, uint8_t out_obs[kObsPacketBytes]) {
    Pgm2MachineState snap{};
    machine_.save_snapshot(snap);
    cache_->put(slot, snap, persist_to_disk);
    pack_obs(out_obs);
}

void Orleg2Bridge::step(
    uint8_t action_id,
    int repeat_frames,
    uint8_t out_obs[kObsPacketBytes],
    Pgm2JitRuntime* runtime
) {
    const int rep = std::max(1, repeat_frames);
    for (int sub_idx = 1; sub_idx <= rep; ++sub_idx) {
        if (vision_enabled_) {
            if (sub_idx == rep - 1) {
                latch_sprite_next();
            } else if (sub_idx == rep) {
                latch_display();
                latch_sprite_next();
            }
        }
        step_one_frame_action(action_id, sub_idx, runtime);
    }
    pack_obs(out_obs);
}

void Orleg2Bridge::step_raw(
    uint8_t bitmask,
    int repeat_frames,
    bool cancel_macro,
    uint8_t out_obs[kObsPacketBytes],
    Pgm2JitRuntime* runtime
) {
    if (cancel_macro) {
        runner_.reset();
    }
    const int rep = std::max(1, repeat_frames);
    for (int i = 0; i < rep; ++i) {
        if (vision_enabled_) {
            if (i == rep - 2) {
                latch_sprite_next();
            } else if (i == rep - 1) {
                latch_display();
                latch_sprite_next();
            }
        }
        step_one_frame_raw(bitmask, runtime);
    }
    pack_obs(out_obs);
}

void Orleg2Bridge::set_hp_mp(int hp, int mp_orbs_plus_1, uint8_t out_obs[kObsPacketBytes]) {
    if (hp > 0) {
        ram_write_i16(kRamHp, static_cast<int16_t>(hp));
    }
    if (mp_orbs_plus_1 > 0) {
        ram_write_u16(kRamMpOrbs, static_cast<uint16_t>(mp_orbs_plus_1 - 1));
    }
    pack_obs(out_obs);
}

}  // namespace pgm2
