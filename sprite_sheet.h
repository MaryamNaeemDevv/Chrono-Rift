#pragma once
#include <SFML/Graphics.hpp>
#include <string>

static const char* HERO_IMAGES[4] = {
    "f1_frames/chrono_f1.png",
    "f1_frames/frog_f1.png",
    "f1_frames/alya_f1.png",
    "f1_frames/magus_f1.png",
};

static const char* ENEMY_IMAGES[9] = {
    "enemies/blob_sprite/images/blob_sprite_02.png",
    "enemies/Cybot_sprite/images/Cybot_sprite_02.png",
    "enemies/Free_Lancer_sprite/images/Free_Lancer_sprite_04.png",
    "enemies/Ghost_of_Cyrus_sprite/Ghost_of_Cyrus_sprite_03.png",
    "enemies/imp_sprite/images/imp_sprite_03.png",
    "enemies/Jinn_Bottle_sprite/images/Jinn_Bottle_sprite_09.png",
    "enemies/Mage_sprite/images/Mage_sprite_15.png",
    "enemies/MotherBrain_sprite/images/MotherBrain_sprite_03.png",
    "enemies/Son_of_the_Sun_sprite/images/Son_of_the_Sun_sprite_04.png",
};

namespace StageLayout {
    constexpr float ARENA_LEFT  = 320.f;
    constexpr float ARENA_RIGHT = 960.f;
    constexpr float ARENA_WIDTH = ARENA_RIGHT - ARENA_LEFT;
    constexpr float ENEMY_ROW_Y = 310.f;
    constexpr float HERO_ROW_Y  = 590.f;
    constexpr float MAX_SPRITE_W = 160.f;
    constexpr float MAX_SPRITE_H = 160.f;
    constexpr float MIN_SPRITE_W =  60.f;
    constexpr float MIN_SPRITE_H =  60.f;

    inline float slot_x(int index, int total) {
        if (total <= 0) return (ARENA_LEFT + ARENA_RIGHT) / 2.f;
        float spacing = ARENA_WIDTH / (float)(total + 1);
        return ARENA_LEFT + spacing * (index + 1);
    }

    inline void slot_size(int total, float& out_w, float& out_h) {
        if (total <= 0) { out_w = MAX_SPRITE_W; out_h = MAX_SPRITE_H; return; }
        float avail = ARENA_WIDTH / (float)total * 0.75f;
        out_w = avail < MAX_SPRITE_W ? avail : MAX_SPRITE_W;
        out_w = out_w > MIN_SPRITE_W ? out_w : MIN_SPRITE_W;
        out_h = out_w < MAX_SPRITE_H ? out_w : MAX_SPRITE_H;
        out_h = out_h > MIN_SPRITE_H ? out_h : MIN_SPRITE_H;
    }
}