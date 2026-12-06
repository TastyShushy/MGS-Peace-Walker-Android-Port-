// Adapted from TeamGDB/Yakumo (MIT License; see native/psprecomp/NOTICE.md).
#pragma once

#include "graphics/ge/ge_state.hpp"

#include <array>
#include <cstdint>
#include <vector>

// Frame interpolation: presents extra frames between two 30fps PSP game frames
// by drawing the older frame's draws with their transforms blended towards the
// newer frame's. Independent of the rendering backend.
namespace pw::gpu::interpolation {

using Matrix = std::array<float, 16>; // column-major, as in DrawCall

// What matching and blending need to know about one draw.
struct DrawSummary {
    std::uint32_t vertex_address{};
    std::uint32_t index_address{};
    std::uint32_t vertex_type{};
    std::uint32_t texture_address{};
    std::uint32_t count{};
    PrimitiveType primitive{};
    std::uint32_t target{}; // framebuffer address drawn into
    bool prepared{};
    std::uint64_t key_hash{};
    std::array<float, 3> eye_translation{};
    bool perspective{};
    bool eligible{};
    bool skinned{}; // the vertices were blended by bone matrices
    Matrix world{};
    Matrix view{};
    Matrix projection{};
};

DrawSummary summarize(const DrawCall &call);
void mark_eligible(std::vector<DrawSummary> &draws, std::uint32_t displayed) noexcept;
[[nodiscard]] bool is_orthographic(const Matrix &projection) noexcept;

// How two consecutive frames' draws correspond.
struct Matching {
    std::vector<std::int32_t> newer_of;
    static constexpr std::int32_t kNoPartner = -1;
    static constexpr std::int32_t kFollowCamera = -2;
    std::uint32_t rejected{};
    std::uint32_t rejected_shared{};
    float max_own_motion{};
    float max_rejected_motion{};
    std::uint32_t repaired{};
    std::uint32_t eligible_older{};
    std::uint32_t eligible_newer{};
    std::uint32_t matched{};
    bool camera_found{};
    float camera_angle_degrees{};
    float camera_distance{};
    Matrix camera{};
    const char *cut{};
    bool continued{};
};

// Thresholds for telling a camera cut or a scene change from motion.
struct CutThresholds {
    float min_matched_fraction{0.5f};
    float max_camera_angle_degrees{30.0f};
    float max_camera_distance{200.0f};
    float continuous_growth{1.5f};
    float continuous_angle_margin_degrees{6.0f};
    float continuous_distance_margin{60.0f};
    float max_continuous_angle_degrees{75.0f};
    float max_continuous_distance{800.0f};
    // 0 turns the guard off (PW_INTERPOLATION_NO_MOTION_GUARD).
    float max_own_motion{120.0f};
    // False pairs instances in drawing order (PW_INTERPOLATION_NO_NEAREST_INSTANCES).
    bool nearest_instances{true};
    std::uint32_t max_nearest_instances{64u};
};

class Matcher {
public:
    const Matching &match(
        const std::vector<DrawSummary> &older, const std::vector<DrawSummary> &newer, const CutThresholds &thresholds);
    void forget_motion() noexcept { previous_blended_ = false; }

private:
    struct Key {
        std::uint32_t vertex_address, index_address, vertex_type, texture_address, count;
        std::uint8_t primitive;
        bool operator==(const Key &) const = default;
    };
    struct KeyHash {
        std::size_t operator()(const Key &key) const noexcept;
    };
    struct Slot {
        Key key{};
        std::int32_t first{-1};
        std::int32_t last{-1};
        std::int32_t cursor{-1};
        std::uint32_t newer_count{};
        std::uint32_t older_count{};
        std::int32_t older_first{-1};
        std::int32_t older_last{-1};
    };
    static Key key_of(const DrawSummary &draw) noexcept;
    void pair_nearest_instances(
        const std::vector<DrawSummary> &older, const std::vector<DrawSummary> &newer, const CutThresholds &thresholds);

public:
    static std::uint64_t hash_of(const DrawSummary &draw) noexcept;
    static std::array<float, 3> eye_translation_of(const DrawSummary &draw) noexcept;

private:
    std::vector<Slot> slots_;
    std::vector<std::int32_t> next_;
    std::vector<std::uint8_t> shared_;
    std::vector<std::int32_t> older_slot_;
    std::vector<std::int32_t> older_next_;
    struct Candidate {
        float distance;
        std::int32_t older;
        std::int32_t newer;
    };
    std::vector<Candidate> candidates_;
    std::vector<std::int32_t> instance_older_, instance_newer_, instance_partner_;
    std::vector<std::uint8_t> instance_taken_;
    std::vector<std::uint8_t> done_slot_;
    Matching result_;
    bool previous_blended_{};
    float previous_angle_degrees_{};
    float previous_distance_{};
};

[[nodiscard]] Matrix blend_affine(const Matrix &a, const Matrix &b, float t) noexcept;
[[nodiscard]] Matrix multiply(const Matrix &a, const Matrix &b) noexcept;
[[nodiscard]] Matrix blend_linear(const Matrix &a, const Matrix &b, float t) noexcept;
[[nodiscard]] float rotation_angle_degrees(const Matrix &a, const Matrix &b) noexcept;

inline constexpr float kMaxScrollStep = 0.1f;
[[nodiscard]] float blend_offset(float from, float to, float t, float max_scroll = kMaxScrollStep) noexcept;
[[nodiscard]] inline bool scrolls(float from, float to, float max_scroll = kMaxScrollStep) noexcept {
    const float step = to > from ? to - from : from - to;
    return step < max_scroll;
}

[[nodiscard]] bool affine_inverse(const Matrix &m, Matrix &out) noexcept;

struct RigidMotion {
    bool valid{};
    float angle{}; // radians
    std::array<float, 3> axis{0.0f, 1.0f, 0.0f};
    std::array<float, 3> centre{};
    std::array<float, 3> slide{};
    std::array<float, 3> translation{};
    Matrix inverse{};
};
[[nodiscard]] RigidMotion rigid_motion(const Matrix &m) noexcept;
[[nodiscard]] Matrix rigid_at(const RigidMotion &motion, float t) noexcept;
[[nodiscard]] Matrix blend_eye(const Matrix &older, const Matrix &newer, const RigidMotion &camera, float t) noexcept;

} // namespace pw::gpu::interpolation
