#include "GameUi.h"
#include "game_types.h"
#include "shm_utils.h"
#include "inventory.h"

#include <SFML/Graphics.hpp>
#include <pthread.h>
#include <semaphore.h>
#include <unistd.h>
#include <cstdio>
#include <cstring>
#include <cstdlib>
#include <cmath>
#include <vector>
#include <string>
#include <algorithm>

// Set to true before render_thread_fn is spawned when running multiplayer.
// The render thread reads this to draw Player 2's side with hero sprites.
static bool g_mp_mode  = false;
static int  g_p1_count = 0;   // number of P1 heroes (entity indices 0..g_p1_count-1)
static int  g_p2_start = -1;  // first entity index belonging to Player 2

void set_mp_mode(bool mp) { g_mp_mode = mp; }
void set_mp_config(int p1_count, int p2_start) {
    g_p1_count = p1_count;
    g_p2_start = p2_start;
}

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

static const char* ENEMY_NAMES_TABLE[9] = {
    "Blob","Cybot","Free Lancer","Ghost of Cyrus",
    "Imp","Jinn Bottle","Mage","Mother Brain","Son of the Sun"
};
static const char* HERO_NAMES_TABLE[4] = {"Chrono","Frog","Alya","Magus"};

static int enemy_desc_index(const char* n) {
    for (int i = 0; i < 9; ++i)
        if (!strcmp(n, ENEMY_NAMES_TABLE[i])) return i;
    return 0;
}
static int hero_desc_index(const char* n) {
    for (int i = 0; i < 4; ++i)
        if (!strcmp(n, HERO_NAMES_TABLE[i])) return i;
    return 0;
}

namespace SL {
    static const float EY = 195.f, HY = 420.f, L = 295.f, R = 985.f, W = R - L;
    static void sz(int n, float& sw, float& sh) {
        sw = n <= 1 ? 150.f : n <= 2 ? 130.f : n <= 4 ? 110.f : 90.f;
        sh = sw * 1.35f;
    }
    static float cx(int slot, int total) {
        float sw, sh; sz(total, sw, sh);
        float gap = total > 1 ? (W - total * sw) / (float)(total - 1) : 0.f;
        return L + slot * (sw + gap) + sw / 2.f;
    }
}

struct Popup { std::string txt; float x, y, alpha, vy; sf::Color col; };
static std::vector<Popup> g_pop;

static void pop_spawn(float x, float y, int a, bool heal, bool sp = false) {
    char b[32];
    if (heal)    snprintf(b, sizeof(b), "+%d HP", a);
    else if (sp) snprintf(b, sizeof(b), "-%d SP", a);
    else         snprintf(b, sizeof(b), "-%d HP", a);
    Popup p;
    p.txt = b; p.x = x + (rand() % 40 - 20); p.y = y - 10.f;
    p.alpha = 255.f; p.vy = -65.f;
    p.col = heal ? sf::Color(80,255,120) : sp ? sf::Color(80,180,255) : sf::Color(255,80,80);
    g_pop.push_back(p);
}

static void bar(sf::RenderWindow& w, float x, float y, float W, float H,
                float pct, sf::Color bg, sf::Color fill, bool glow = false) {
    if (pct < 0) pct = 0;
    if (pct > 1) pct = 1;
    sf::RectangleShape b({W, H}); b.setPosition(x, y); b.setFillColor(bg);
    if (glow) { b.setOutlineThickness(1.5f); b.setOutlineColor(sf::Color(255,255,80,200)); }
    w.draw(b);
    sf::RectangleShape f({W * pct, H}); f.setPosition(x, y); f.setFillColor(fill); w.draw(f);
}

static void panel(sf::RenderWindow& w, float x, float y, float W, float H,
                  sf::Color bg, sf::Color edge, float th = 2.f) {
    sf::RectangleShape p({W, H}); p.setPosition(x, y);
    p.setFillColor(bg); p.setOutlineThickness(th); p.setOutlineColor(edge); w.draw(p);
}

static void txt(sf::RenderWindow& w, sf::Font& f, const char* s,
                float x, float y, int sz, sf::Color c) {
    sf::Text t(s, f, (unsigned)sz); t.setFillColor(c); t.setPosition(x, y); w.draw(t);
}

static void txtc(sf::RenderWindow& w, sf::Font& f, const char* s,
                 float cx, float y, int sz, sf::Color c) {
    sf::Text t(s, f, (unsigned)sz); t.setFillColor(c);
    t.setPosition(cx - t.getGlobalBounds().width / 2.f, y); w.draw(t);
}

static void spr_c(sf::RenderWindow& w, sf::Texture& tex,
                  float cx, float cy, float sw, float sh, float al = 255.f) {
    sf::Sprite s(tex); auto lb = s.getLocalBounds();
    if (!lb.width || !lb.height) return;
    s.setScale(sw / lb.width, sh / lb.height);
    s.setPosition(cx - sw / 2.f, cy - sh / 2.f);
    s.setColor(sf::Color(255,255,255,(sf::Uint8)al)); w.draw(s);
}

static void draw_row(sf::RenderWindow& win, sf::Font& font, const EntityState& e,
                     float ex, float ey, bool is_enemy, bool acting, bool targeted) {
    if ((acting || targeted) && e.active) {
        sf::RectangleShape hl({244.f, 84.f}); hl.setPosition(ex - 3.f, ey - 3.f);
        hl.setFillColor(sf::Color(0,0,0,0));
        hl.setOutlineThickness(acting ? 2.5f : 1.5f);
        hl.setOutlineColor(acting ? sf::Color(255,215,0,220) : sf::Color(255,100,100,180));
        win.draw(hl);
    }
    sf::Color nc = !e.active ? sf::Color(80,80,80) : acting ? sf::Color(255,215,0) :
        targeted ? sf::Color(255,120,120) : is_enemy ? sf::Color(220,160,160) : sf::Color(160,220,160);
    txt(win, font, e.name, ex, ey, 13, nc);
    if (!e.active) {
        txt(win, font, is_enemy ? "[DEAD]" : "[FALLEN]", ex + 100.f, ey, 11, sf::Color(120,40,40));
        return;
    }
    bool hl = acting || targeted;
    bar(win, ex, ey + 18.f, 240.f, 11.f, (float)e.hp / e.hp_max,
        sf::Color(60,15,15), is_enemy ? sf::Color(200,50,50) : sf::Color(80,200,80), hl);
    char b[32]; snprintf(b, sizeof(b), "HP %d/%d", e.hp, e.hp_max);
    txt(win, font, b, ex, ey + 32.f, 10, is_enemy ? sf::Color(180,120,120) : sf::Color(120,180,120));
    bar(win, ex, ey + 48.f, 240.f, 8.f, (float)e.stamina / e.stamina_max,
        sf::Color(15,40,60), sf::Color(50,180,220), hl);
    snprintf(b, sizeof(b), "SP %d/%d", e.stamina, e.stamina_max);
    txt(win, font, b, ex, ey + 59.f, 10, sf::Color(100,160,180));
}

static const sf::Color WC[9] = {
    sf::Color(255,200,50),sf::Color(140,200,255),sf::Color(200,80,80),
    sf::Color(80,200,120),sf::Color(200,120,255),sf::Color(255,160,60),
    sf::Color(60,220,220),sf::Color(200,200,200),sf::Color(255,100,180),
};
static const char* WA[9] = {"SOL","LUN","IRN","VNM","THD","OBS","FRS","SPL","ECL"};

static void inv_strip(sf::RenderWindow& win, sf::Font& font, const EntityState& e, float px, float py) {
    const float SW = 690.f, SH = 52.f;
    panel(win, px, py, SW, SH, sf::Color(10,10,30,225), sf::Color(60,60,130), 1.5f);
    txt(win, font, e.name, px + 6.f, py + 4.f, 11, sf::Color(180,255,180));
    const float slw = (SW - 12.f) / INVENTORY_SLOTS, slh = 28.f, sly = py + 20.f;
    for (int s = 0; s < INVENTORY_SLOTS; ++s) {
        float sx = px + 6.f + s * slw; int wid = e.inventory.slots[s];
        sf::RectangleShape sb({slw - 1.f, slh}); sb.setPosition(sx, sly);
        sb.setFillColor(wid < 0 ? sf::Color(22,22,48) : WC[wid % 9]);
        sb.setOutlineThickness(0.5f); sb.setOutlineColor(sf::Color(50,50,80)); win.draw(sb);
        if (wid >= 0 && (s == 0 || e.inventory.slots[s-1] != wid)) {
            sf::Text at(WA[wid % 9], font, 8); at.setFillColor(sf::Color(10,10,10));
            at.setPosition(sx + 1.f, sly + 8.f); win.draw(at);
        }
    }
    if (e.inventory.lts_count > 0) {
        char b[32]; snprintf(b, sizeof(b), "LTS:%d", e.inventory.lts_count);
        sf::Text lt(b, font, 10); lt.setFillColor(sf::Color(200,180,80));
        lt.setPosition(px + SW - lt.getGlobalBounds().width - 6.f, py + 4.f); win.draw(lt);
    }
}

enum Phase { PH_MAIN, PH_TARGET, PH_WEAPON, PH_LTS, PH_PICKUP };

struct MS {
    bool active = false; int actor_id = -1; Phase phase = PH_MAIN;
    int main_sel = 0, tgt_cur = 0, wpn_cur = 0, lts_cur = 0;
    int enemy_ids[MAX_ENTITIES]; int enemy_cnt = 0;
    int su[INVENTORY_SLOTS]; int su_cnt = 0;
    WeaponID pickup_wid = WPN_NONE; int pickup_sel = 0;
};

// Build the list of targetable opponents for the acting entity.
// SP: always ET_ENEMY entities.
// MP: if actor is P1 (id < g_p2_start) → targets are P2; if actor is P2 → targets are P1.
static void build_enemies(GameState* gs, MS& ms) {
    ms.enemy_cnt = 0;
    if (!g_mp_mode) {
        for (int i = 0; i < gs->entity_count; ++i)
            if (gs->entities[i].type == ET_ENEMY && gs->entities[i].active)
                ms.enemy_ids[ms.enemy_cnt++] = i;
    } else {
        bool actor_is_p1 = (ms.actor_id >= 0 && ms.actor_id < g_p2_start);
        for (int i = 0; i < gs->entity_count; ++i) {
            if (!gs->entities[i].active) continue;
            bool is_p2 = (i >= g_p2_start);
            // P1 actors target P2 heroes; P2 actors target P1 heroes
            if (actor_is_p1 == is_p2)
                ms.enemy_ids[ms.enemy_cnt++] = i;
        }
    }
}

static void build_wpns(const EntityState& a, MS& ms) {
    ms.su_cnt = 0;
    for (int s = 0; s < INVENTORY_SLOTS; ++s) {
        int wid = a.inventory.slots[s]; if (wid < 0) continue;
        bool dup = false;
        for (int k = 0; k < ms.su_cnt; ++k)
            if (a.inventory.slots[ms.su[k]] == wid) { dup = true; break; }
        if (!dup) ms.su[ms.su_cnt++] = s;
    }
}

static void draw_menu(sf::RenderWindow& win, sf::Font& font, GameState* gs, const MS& ms) {
    if (!ms.active || ms.actor_id < 0) return;
    const EntityState& actor = gs->entities[ms.actor_id];
    const float PX = 295.f, PY = 450.f, PW = 690.f, PH = 262.f;

    // Colour the panel border by which player is acting
    bool actor_is_p2 = g_mp_mode && (ms.actor_id >= g_p2_start);
    sf::Color border = actor_is_p2 ? sf::Color(60,80,200) : sf::Color(80,80,180);
    panel(win, PX, PY, PW, PH, sf::Color(8,8,22,238), border, 2.f);

    char hdr[80];
    if (g_mp_mode)
        snprintf(hdr, sizeof(hdr), "[%s] %s's Turn", actor_is_p2 ? "P2" : "P1", actor.name);
    else
        snprintf(hdr, sizeof(hdr), "%s's Turn", actor.name);
    sf::Color hdrCol = actor_is_p2 ? sf::Color(80,160,255) : sf::Color(255,215,0);
    txtc(win, font, hdr, PX + PW / 2.f, PY + 7.f, 15, hdrCol);

    // Key hint strings differ by player
    const char* nav_hint  = actor_is_p2
        ? "UP/DOWN navigate  |  ENTER/Num1-7 confirm  |  BACKSPACE quit"
        : "W/S navigate  |  ENTER/1-7 confirm  |  Q quit";
    const char* sel_hint  = actor_is_p2
        ? "UP/DOWN select  |  ENTER confirm  |  RSHIFT back"
        : "W/S select  |  ENTER confirm  |  ESC back";
    const char* pick_hint = actor_is_p2
        ? "LEFT/RIGHT choose  |  ENTER confirm"
        : "A/D choose  |  ENTER confirm";

    if (ms.phase == PH_PICKUP) {
        int wid = (int)ms.pickup_wid;
        char wl[128]; snprintf(wl, sizeof(wl), "Enemy dropped: %s  (DMG %d, size %d%s)",
            WEAPON_TABLE[wid].name, WEAPON_TABLE[wid].damage, WEAPON_TABLE[wid].slot_size,
            WEAPON_TABLE[wid].is_artifact ? " [ARTIFACT]" : "");
        txt(win, font, wl, PX + 18.f, PY + 36.f, 12, sf::Color(255,220,80));
        char al[80]; snprintf(al, sizeof(al), "%s - pick it up?", actor.name);
        txtc(win, font, al, PX + PW / 2.f, PY + 62.f, 13, sf::Color(220,220,220));
        const char* opts[2] = {"[ Y ]  Yes, pick up","[ N ]  No, leave it"};
        sf::Color ocols[2] = {sf::Color(60,140,60),sf::Color(140,60,60)};
        for (int i = 0; i < 2; ++i) {
            float bx = PX + 90.f + i * 260.f;
            sf::RectangleShape btn({200.f, 36.f}); btn.setPosition(bx, PY + 95.f);
            btn.setFillColor(i == ms.pickup_sel ? ocols[i] : sf::Color(30,30,50));
            btn.setOutlineThickness(i == ms.pickup_sel ? 2.f : 1.f);
            btn.setOutlineColor(i == ms.pickup_sel ? sf::Color(255,215,0) : sf::Color(60,60,80));
            win.draw(btn);
            txtc(win, font, opts[i], bx + 100.f, PY + 105.f, 12,
                i == ms.pickup_sel ? sf::Color(255,215,0) : sf::Color(140,140,140));
        }
        txtc(win, font, pick_hint, PX + PW / 2.f, PY + PH - 18.f, 10, sf::Color(100,100,130));
        return;
    }
    if (ms.phase == PH_MAIN) {
        bool can_ult = Allocator::has_ultimate_eligibility(actor.inventory);
        static const char* LABS[7] = {
            "Strike","Exhaust","Use Weapon","Swap In from LTS",
            "Heal (+10% HP)","Skip","Ultimate Ability"
        };
        for (int i = 0; i < 7; ++i) {
            int col = i / 4, row = i % 4;
            float ix = PX + 18.f + col * 340.f, iy = PY + 32.f + row * 28.f;
            bool hi = (i == ms.main_sel), dim = (i == 6 && !can_ult);
            if (hi) {
                sf::RectangleShape hl({328.f, 24.f}); hl.setPosition(ix - 4.f, iy - 1.f);
                hl.setFillColor(sf::Color(50,50,130,210)); win.draw(hl);
            }
            char ln[64]; snprintf(ln, sizeof(ln), "[%d] %s", i + 1, LABS[i]);
            txt(win, font, ln, ix, iy, 13,
                dim ? sf::Color(70,70,70) : hi ? sf::Color(255,215,0) : sf::Color(200,200,220));
        }
        txtc(win, font, nav_hint, PX + PW / 2.f, PY + PH - 18.f, 10, sf::Color(100,100,130));
        return;
    }
    if (ms.phase == PH_TARGET) {
        txt(win, font, "Select target:", PX + 18.f, PY + 32.f, 13, sf::Color(220,160,100));
        for (int i = 0; i < ms.enemy_cnt; ++i) {
            float iy = PY + 56.f + i * 28.f; bool hi = (i == ms.tgt_cur);
            if (hi) {
                sf::RectangleShape hl({PW - 20.f, 24.f}); hl.setPosition(PX + 10.f, iy - 1.f);
                hl.setFillColor(sf::Color(80,20,20,210)); win.draw(hl);
            }
            const EntityState& en = gs->entities[ms.enemy_ids[i]];
            char ln[128]; snprintf(ln, sizeof(ln), "%s%-16s  HP %d/%d  SP %d/%d",
                hi ? "> " : "  ", en.name, en.hp, en.hp_max, en.stamina, en.stamina_max);
            txt(win, font, ln, PX + 18.f, iy, 12, hi ? sf::Color(255,100,100) : sf::Color(200,170,170));
        }
        txtc(win, font, sel_hint, PX + PW / 2.f, PY + PH - 18.f, 10, sf::Color(100,100,130));
        return;
    }
    if (ms.phase == PH_WEAPON) {
        txt(win, font, "Choose weapon from inventory:", PX + 18.f, PY + 32.f, 13, sf::Color(180,210,255));
        if (ms.su_cnt == 0) {
            txt(win, font, "  (inventory is empty)", PX + 18.f, PY + 60.f, 12, sf::Color(100,100,100));
        } else {
            int ss = ms.wpn_cur > 4 ? ms.wpn_cur - 4 : 0;
            for (int ri = 0; ri < 5 && ss + ri < ms.su_cnt; ++ri) {
                int idx = ss + ri, s = ms.su[idx], wid = actor.inventory.slots[s];
                bool hi = (idx == ms.wpn_cur); float iy = PY + 56.f + ri * 28.f;
                if (hi) {
                    sf::RectangleShape hl({PW - 20.f, 24.f}); hl.setPosition(PX + 10.f, iy - 1.f);
                    hl.setFillColor(sf::Color(25,45,100,215)); win.draw(hl);
                }
                char ln[128]; snprintf(ln, sizeof(ln), "%s[slot %2d] %-16s  DMG %d%s",
                    hi ? "> " : "  ", s, WEAPON_TABLE[wid].name, WEAPON_TABLE[wid].damage,
                    WEAPON_TABLE[wid].is_artifact ? " [ART]" : "");
                txt(win, font, ln, PX + 18.f, iy, 12, hi ? sf::Color(120,200,255) : sf::Color(160,190,220));
            }
        }
        txtc(win, font, sel_hint, PX + PW / 2.f, PY + PH - 18.f, 10, sf::Color(100,100,130));
        return;
    }
    if (ms.phase == PH_LTS) {
        txt(win, font, "Swap in from long-term storage:", PX + 18.f, PY + 32.f, 13, sf::Color(220,200,120));
        int n = actor.inventory.lts_count;
        if (n == 0) {
            txt(win, font, "  (LTS is empty)", PX + 18.f, PY + 60.f, 12, sf::Color(100,100,100));
        } else {
            for (int i = 0; i < n && i < 7; ++i) {
                int wid = actor.inventory.lts[i]; bool hi = (i == ms.lts_cur);
                float iy = PY + 56.f + i * 26.f;
                if (hi) {
                    sf::RectangleShape hl({PW - 20.f, 22.f}); hl.setPosition(PX + 10.f, iy - 1.f);
                    hl.setFillColor(sf::Color(55,45,15,215)); win.draw(hl);
                }
                char ln[128]; snprintf(ln, sizeof(ln), "%s%-18s  DMG %d  size %d",
                    hi ? "> " : "  ", WEAPON_TABLE[wid].name, WEAPON_TABLE[wid].damage, WEAPON_TABLE[wid].slot_size);
                txt(win, font, ln, PX + 18.f, iy, 12, hi ? sf::Color(255,220,80) : sf::Color(200,190,150));
            }
        }
        txtc(win, font, sel_hint, PX + PW / 2.f, PY + PH - 18.f, 10, sf::Color(100,100,130));
        return;
    }
}

static bool handle_event(const sf::Event& ev, GameState* gs, MS& ms, EntityAction* out) {
    if (!ms.active || ms.actor_id < 0) return false;
    if (ev.type != sf::Event::KeyPressed) return false;
    const EntityState& actor = gs->entities[ms.actor_id];
    bool can_ult = Allocator::has_ultimate_eligibility(actor.inventory);

    // In MP, P2 uses arrow keys / numpad / RShift / Backspace.
    // P1 always uses WASD / number row / Q / ESC.
    bool is_p2 = g_mp_mode && (ms.actor_id >= g_p2_start);

    // Map raw key to abstract actions so the rest of the logic is shared.
    // Defined per-player, keeps the switch below clean.
    sf::Keyboard::Key k = ev.key.code;

    bool key_up     = is_p2 ? (k == sf::Keyboard::Up)
                             : (k == sf::Keyboard::W || k == sf::Keyboard::Up);
    bool key_down   = is_p2 ? (k == sf::Keyboard::Down)
                             : (k == sf::Keyboard::S || k == sf::Keyboard::Down);
    bool key_left   = is_p2 ? (k == sf::Keyboard::Left)
                             : (k == sf::Keyboard::A || k == sf::Keyboard::Left);
    bool key_right  = is_p2 ? (k == sf::Keyboard::Right)
                             : (k == sf::Keyboard::D || k == sf::Keyboard::Right);
    bool key_confirm= (k == sf::Keyboard::Return || k == sf::Keyboard::Space);
    bool key_back   = is_p2 ? (k == sf::Keyboard::RShift)
                             : (k == sf::Keyboard::Escape);
    bool key_quit   = is_p2 ? (k == sf::Keyboard::BackSpace)
                             : (k == sf::Keyboard::Q);

    // Number shortcuts: P1 = number row, P2 = numpad
    int num_pressed = -1;
    if (!is_p2) {
        if (k==sf::Keyboard::Num1) num_pressed=0;
        else if (k==sf::Keyboard::Num2) num_pressed=1;
        else if (k==sf::Keyboard::Num3) num_pressed=2;
        else if (k==sf::Keyboard::Num4) num_pressed=3;
        else if (k==sf::Keyboard::Num5) num_pressed=4;
        else if (k==sf::Keyboard::Num6) num_pressed=5;
        else if (k==sf::Keyboard::Num7) num_pressed=6;
    } else {
        if (k==sf::Keyboard::Numpad1) num_pressed=0;
        else if (k==sf::Keyboard::Numpad2) num_pressed=1;
        else if (k==sf::Keyboard::Numpad3) num_pressed=2;
        else if (k==sf::Keyboard::Numpad4) num_pressed=3;
        else if (k==sf::Keyboard::Numpad5) num_pressed=4;
        else if (k==sf::Keyboard::Numpad6) num_pressed=5;
        else if (k==sf::Keyboard::Numpad7) num_pressed=6;
    }

    // Y/N shortcuts: shared for pickup (both players use Y/N)
    bool key_y = (k == sf::Keyboard::Y);
    bool key_n = (k == sf::Keyboard::N);

    if (ms.phase == PH_PICKUP) {
        if (key_left  || key_up)   { ms.pickup_sel = 0; return false; }
        if (key_right || key_down) { ms.pickup_sel = 1; return false; }
        if (key_y) { ms.pickup_sel = 0; goto cpickup; }
        if (key_n) { ms.pickup_sel = 1; goto cpickup; }
        if (key_confirm) {
        cpickup:
            out->entity_id = ms.actor_id;
            if (ms.pickup_sel == 0) { out->type = ACT_PICKUP_WEAPON; out->pickup_weapon = ms.pickup_wid; }
            else out->type = ACT_DECLINE_PICKUP;
            return true;
        }
        return false;
    }

    if (ms.phase == PH_MAIN) {
        if (key_up)   { ms.main_sel = (ms.main_sel - 1 + 7) % 7; return false; }
        if (key_down) { ms.main_sel = (ms.main_sel + 1) % 7;     return false; }
        if (key_quit) { out->entity_id = ms.actor_id; out->type = ACT_QUIT; return true; }
        if (num_pressed >= 0) { ms.main_sel = num_pressed; goto cmain; }
        if (key_confirm) {
        cmain:
            switch (ms.main_sel) {
            case 0: case 1:
                if (ms.enemy_cnt > 0) { ms.phase = PH_TARGET; ms.tgt_cur = 0; }
                break;
            case 2:
                build_wpns(actor, ms); ms.wpn_cur = 0; ms.phase = PH_WEAPON;
                break;
            case 3:
                ms.lts_cur = 0; ms.phase = PH_LTS;
                break;
            case 4:
                out->entity_id = ms.actor_id; out->type = ACT_HEAL; return true;
            case 5:
                out->entity_id = ms.actor_id; out->type = ACT_SKIP; return true;
            case 6:
                if (can_ult) { out->entity_id = ms.actor_id; out->type = ACT_ULTIMATE; return true; }
                break;
            }
        }
        return false;
    }

    if (ms.phase == PH_TARGET) {
        if (key_up   && ms.enemy_cnt > 0) { ms.tgt_cur = (ms.tgt_cur - 1 + ms.enemy_cnt) % ms.enemy_cnt; return false; }
        if (key_down && ms.enemy_cnt > 0) { ms.tgt_cur = (ms.tgt_cur + 1) % ms.enemy_cnt;               return false; }
        if (key_back) { ms.phase = (ms.main_sel == 2) ? PH_WEAPON : PH_MAIN; return false; }
        if (key_confirm) {
            if (ms.enemy_cnt == 0 || !gs->entities[ms.enemy_ids[ms.tgt_cur]].active) return false;
            out->entity_id = ms.actor_id;
            out->target_id = ms.enemy_ids[ms.tgt_cur];
            if (ms.main_sel == 0)      out->type = ACT_STRIKE;
            else if (ms.main_sel == 1) out->type = ACT_EXHAUST;
            else { out->type = ACT_USE_WEAPON; out->weapon_slot = ms.su[ms.wpn_cur]; }
            return true;
        }
        return false;
    }

    if (ms.phase == PH_WEAPON) {
        int n = ms.su_cnt;
        if (key_up   && n > 0) { ms.wpn_cur = (ms.wpn_cur - 1 + n) % n; return false; }
        if (key_down && n > 0) { ms.wpn_cur = (ms.wpn_cur + 1) % n;     return false; }
        if (key_back) { ms.phase = PH_MAIN; return false; }
        if (key_confirm && n > 0 && ms.enemy_cnt > 0) {
            ms.main_sel = 2; ms.phase = PH_TARGET; ms.tgt_cur = 0;
        }
        return false;
    }

    if (ms.phase == PH_LTS) {
        int n = actor.inventory.lts_count;
        if (key_up   && n > 0) { ms.lts_cur = (ms.lts_cur - 1 + n) % n; return false; }
        if (key_down && n > 0) { ms.lts_cur = (ms.lts_cur + 1) % n;     return false; }
        if (key_back) { ms.phase = PH_MAIN; return false; }
        if (key_confirm && n > 0) {
            out->entity_id = ms.actor_id; out->type = ACT_SWAP_IN;
            out->swap_in_weapon = (WeaponID)actor.inventory.lts[ms.lts_cur];
            return true;
        }
        return false;
    }
    return false;
}

struct TurnSlot {
    pthread_mutex_t mx;
    pthread_cond_t  cv;           // listener signals: new slot ready
    pthread_cond_t  cv_consumed;  // render thread signals: slot has been consumed
    bool     pending;
    int      actor_id;
    bool     is_pickup;
    WeaponID pickup_wid;
};
static TurnSlot g_slot;

struct LArg { GameState* gs; };

static void* listener_fn(void* arg) {
    GameState* gs = static_cast<LArg*>(arg)->gs;
    delete static_cast<LArg*>(arg);

    while (!gs->game_over) {
        if (sem_wait(&gs->turn_grant_hip) != 0) break;
        if (gs->game_over) break;

        pthread_mutex_lock(&gs->state_mutex);
        int      aid  = gs->current_turn_entity;
        bool     isp  = gs->weapon_drop_pending.active;
        WeaponID pwid = gs->weapon_drop_pending.weapon_id;
        pthread_mutex_unlock(&gs->state_mutex);

        if (aid < 0) continue;

        pthread_mutex_lock(&g_slot.mx);
        // Block until the render thread has consumed the previous slot.
        // Without this, a fast arbiter can overwrite a pending slot before
        // the render loop's next frame picks it up — ms never activates,
        // the UI shows the log instead of the action menu, and the arbiter
        // blocks forever on action_ready.
        while (g_slot.pending && !gs->game_over)
            pthread_cond_wait(&g_slot.cv_consumed, &g_slot.mx);

        if (!gs->game_over) {
            g_slot.pending    = true;
            g_slot.actor_id   = aid;
            g_slot.is_pickup  = isp;
            g_slot.pickup_wid = pwid;
            pthread_cond_signal(&g_slot.cv);
        }
        pthread_mutex_unlock(&g_slot.mx);
    }
    return nullptr;
}

static void draw_log(sf::RenderWindow& win, sf::Font& font, GameState* gs,
                     float px, float py, float pw, float ph) {
    panel(win, px, py, pw, ph, sf::Color(8,8,20,215), sf::Color(50,50,100), 1.5f);
    txtc(win, font, "ACTION LOG", px + pw / 2.f, py + 4.f, 11, sf::Color(110,110,170));
    int vis = (int)((ph - 22.f) / 14.f);
    int start = (gs->log_head - gs->log_count + ACTION_LOG_LEN) % ACTION_LOG_LEN;
    int disp = gs->log_count < vis ? gs->log_count : vis;
    int off = gs->log_count - disp;
    for (int i = 0; i < disp; ++i) {
        int idx = (start + off + i) % ACTION_LOG_LEN;
        float fade = 0.45f + 0.55f * (float)(i + 1) / disp;
        sf::Text ln(gs->log_msgs[idx], font, 11);
        ln.setFillColor(sf::Color(180,180,210,(sf::Uint8)(255 * fade)));
        ln.setPosition(px + 6.f, py + 20.f + i * 14.f); win.draw(ln);
    }
}

// ---------------------------------------------------------------------------
// Generalised hero selection — used for both SP and each MP player
// selected_out[4] is filled with which heroes were chosen (by index 0-3).
// Returns number selected (0 = cancelled).
// ---------------------------------------------------------------------------
int run_selection_screen_for(sf::Font& font, const char* player_label,
                             bool selected_out[4]) {
    sf::RenderWindow window(sf::VideoMode(1280, 720), "Chrono Rift - Select Heroes");
    window.setFramerateLimit(60);
    sf::Texture bgt; bgt.loadFromFile("bg1/bg1_03.png");
    sf::Sprite bg(bgt); bg.setScale(1280.f / bgt.getSize().x, 720.f / bgt.getSize().y);
    sf::Texture htex[4]; sf::Sprite hspr[4];
    for (int i = 0; i < 4; ++i) {
        htex[i].loadFromFile(HERO_IMAGES[i]); hspr[i].setTexture(htex[i]);
        hspr[i].setScale(120.f / htex[i].getSize().x, 160.f / htex[i].getSize().y);
    }
    const float cw = 160.f, sp = 220.f, cy = 220.f, tw = 4 * cw + 3 * (sp - cw);
    const float sx = (1280.f - tw) / 2.f;
    sf::RectangleShape cards[4];
    for (int i = 0; i < 4; ++i) {
        float x = sx + i * sp; cards[i].setSize({cw, 200.f}); cards[i].setPosition(x, cy);
        hspr[i].setPosition(x + 20.f, cy + 20.f);
    }
    bool sel[4] = {}; int cursor = 0;
    for (int i = 0; i < 4; ++i) selected_out[i] = false;

    while (window.isOpen()) {
        sf::Event ev;
        while (window.pollEvent(ev)) {
            if (ev.type == sf::Event::Closed) return 0;
            if (ev.type == sf::Event::KeyPressed) {
                switch (ev.key.code) {
                case sf::Keyboard::A: case sf::Keyboard::Left:  cursor = (cursor + 3) % 4; break;
                case sf::Keyboard::D: case sf::Keyboard::Right: cursor = (cursor + 1) % 4; break;
                case sf::Keyboard::Space: case sf::Keyboard::S: sel[cursor] = !sel[cursor]; break;
                case sf::Keyboard::Return: {
                    int c = 0; for (int i = 0; i < 4; ++i) if (sel[i]) c++;
                    if (c >= 1) {
                        for (int i = 0; i < 4; ++i) selected_out[i] = sel[i];
                        window.close(); return c;
                    }
                    break;
                }
                case sf::Keyboard::Escape: return 0;
                default: break;
                }
            }
        }
        int chosen = 0; for (int i = 0; i < 4; ++i) if (sel[i]) chosen++;
        window.clear(sf::Color(10,10,20)); window.draw(bg);

        // Title shows whose turn it is to pick
        char title[64]; snprintf(title, sizeof(title), "%s — SELECT HEROES  (1-4)", player_label);
        txtc(window, font, title, 640.f, 58.f, 26, sf::Color(220,200,100));
        txtc(window, font, "A/D navigate  |  SPACE toggle  |  ENTER confirm", 640.f, 105.f, 15, sf::Color(160,160,160));

        for (int i = 0; i < 4; ++i) {
            bool hi = (i == cursor), s = sel[i];
            cards[i].setFillColor((hi && s) ? sf::Color(60,60,120,240) : hi ? sf::Color(50,40,80,220) :
                s ? sf::Color(40,40,80,230) : sf::Color(20,20,40,200));
            cards[i].setOutlineThickness(hi ? 5.f : s ? 3.f : 2.f);
            cards[i].setOutlineColor(hi ? sf::Color::White : s ? sf::Color(255,215,0) : sf::Color(80,80,120));
            window.draw(cards[i]); window.draw(hspr[i]);
            sf::Text nm(HERO_NAMES_TABLE[i], font, 16);
            nm.setFillColor(s ? sf::Color(255,215,0) : hi ? sf::Color::White : sf::Color(180,180,180));
            nm.setPosition(cards[i].getPosition().x + cw / 2.f - nm.getGlobalBounds().width / 2.f, cy + 205.f);
            window.draw(nm);
            if (s) {
                sf::Text ck("* SELECTED", font, 13); ck.setFillColor(sf::Color(100,255,100));
                ck.setPosition(cards[i].getPosition().x + 30.f, cy + 170.f); window.draw(ck);
            }
            if (hi) {
                sf::Text ar("v", font, 20); ar.setFillColor(sf::Color::White);
                ar.setPosition(cards[i].getPosition().x + cw / 2.f - 8.f, cy - 35.f); window.draw(ar);
            }
        }
        char buf[40]; snprintf(buf, sizeof(buf), "Heroes selected: %d / 4", chosen);
        txt(window, font, buf, 510.f, 540.f, 18, sf::Color(200,200,255));
        sf::RectangleShape btn({200.f, 50.f}); btn.setPosition(540.f, 580.f);
        btn.setFillColor(chosen >= 1 ? sf::Color(60,120,60) : sf::Color(40,40,40));
        btn.setOutlineThickness(2.f); btn.setOutlineColor(sf::Color::Green); window.draw(btn);
        txtc(window, font, "START GAME", 640.f, 593.f, 20, sf::Color::White);
        window.display();
    }
    return 0;
}

// ---------------------------------------------------------------------------
// Single-player selection — thin wrapper, keeps identical external behaviour
// ---------------------------------------------------------------------------
int run_selection_screen(sf::Font& font) {
    bool sel[4] = {};
    return run_selection_screen_for(font, "Single Player", sel);
}

// ---------------------------------------------------------------------------
// Mode picker: shown before everything else
// Returns 0 = quit, 1 = single player, 2 = multiplayer
// ---------------------------------------------------------------------------
int run_mode_screen(sf::Font& font) {
    sf::RenderWindow window(sf::VideoMode(1280, 720), "Chrono Rift");
    window.setFramerateLimit(60);
    sf::Texture bgt; bgt.loadFromFile("bg1/bg1_03.png");
    sf::Sprite bg(bgt); bg.setScale(1280.f / bgt.getSize().x, 720.f / bgt.getSize().y);

    int sel = 0; // 0 = single, 1 = multiplayer
    while (window.isOpen()) {
        sf::Event ev;
        while (window.pollEvent(ev)) {
            if (ev.type == sf::Event::Closed) return 0;
            if (ev.type == sf::Event::KeyPressed) {
                switch (ev.key.code) {
                case sf::Keyboard::W: case sf::Keyboard::Up:
                case sf::Keyboard::A: case sf::Keyboard::Left:  sel = 0; break;
                case sf::Keyboard::S: case sf::Keyboard::Down:
                case sf::Keyboard::D: case sf::Keyboard::Right: sel = 1; break;
                case sf::Keyboard::Return: case sf::Keyboard::Space:
                    window.close(); return sel + 1;
                case sf::Keyboard::Escape: return 0;
                default: break;
                }
            }
        }
        window.clear(sf::Color(5,5,15)); window.draw(bg);

        // Dark overlay
        sf::RectangleShape ov({1280.f,720.f}); ov.setFillColor(sf::Color(0,0,0,160)); window.draw(ov);

        txtc(window, font, "CHRONO RIFT", 640.f, 120.f, 64, sf::Color(255,215,0));
        txtc(window, font, "Select Game Mode", 640.f, 220.f, 22, sf::Color(180,180,200));

        struct ModeBtn { const char* label; const char* sub; float y; sf::Color edge; };
        ModeBtn btns[2] = {
            {"Single Player",  "Human vs AI enemies",    320.f, sf::Color(80,200,80)},
            {"2-Player Local", "Human vs Human",         430.f, sf::Color(80,160,255)},
        };
        for (int i = 0; i < 2; ++i) {
            bool hi = (i == sel);
            sf::RectangleShape b({420.f, 80.f}); b.setPosition(430.f, btns[i].y);
            b.setFillColor(hi ? sf::Color(30,30,70,240) : sf::Color(15,15,35,210));
            b.setOutlineThickness(hi ? 3.f : 1.5f);
            b.setOutlineColor(hi ? btns[i].edge : sf::Color(60,60,90));
            window.draw(b);
            txtc(window, font, btns[i].label, 640.f, btns[i].y + 14.f, 20,
                 hi ? btns[i].edge : sf::Color(140,140,160));
            txtc(window, font, btns[i].sub, 640.f, btns[i].y + 46.f, 13,
                 hi ? sf::Color(200,200,200) : sf::Color(90,90,110));
        }
        txtc(window, font, "W/S or Arrow Keys to choose  |  ENTER to confirm", 640.f, 580.f, 14, sf::Color(100,100,130));
        window.display();
    }
    return 0;
}

void* render_thread_fn(void* arg) {
    GameState* gs = static_cast<GameState*>(arg);

    pthread_mutex_init(&g_slot.mx, nullptr);
    pthread_cond_init(&g_slot.cv, nullptr);
    pthread_cond_init(&g_slot.cv_consumed, nullptr);
    g_slot.pending  = false;
    g_slot.actor_id = -1;

    pthread_t ltid;
    auto* la = new LArg{gs};
    pthread_create(&ltid, nullptr, listener_fn, la);

    sf::RenderWindow window(sf::VideoMode(1280, 720), "Chrono Rift");
    window.setFramerateLimit(60);

    sf::Font font;
    if (!font.loadFromFile("/usr/share/fonts/truetype/dejavu/DejaVuSansMono.ttf"))
        font.loadFromFile("/usr/share/fonts/truetype/liberation/LiberationMono-Regular.ttf");

    sf::Texture bg1t, bg2t;
    bg1t.setRepeated(true);
    bg1t.loadFromFile("level_bg/layered_bg.png");
    bg2t.loadFromFile("level_bg/level_bg.png");
    sf::Sprite bg1(bg1t), bg2(bg2t);
    bg1.setScale(1280.f / bg1t.getSize().x, 720.f / bg1t.getSize().y);
    float s2 = 720.f / bg2t.getSize().y; bg2.setScale(s2, s2);
    bg2.setPosition((1280.f - bg2t.getSize().x * s2) / 2.f, 0.f);
    float scy = 0.f;

    sf::Texture htex[4];
    for (int i = 0; i < 4; ++i) htex[i].loadFromFile(HERO_IMAGES[i]);

    // etex holds textures for the "opposing side" (top arena slot).
    // SP: enemy sprites by name. MP: P2 hero sprites by name.
    sf::Texture etex[MAX_ENTITIES] = {};
    for (int i = 0; i < gs->entity_count; ++i) {
        bool is_top_side = g_mp_mode ? (i >= g_p2_start)
                                     : (gs->entities[i].type == ET_ENEMY);
        if (is_top_side) {
            if (g_mp_mode)
                etex[i].loadFromFile(HERO_IMAGES[hero_desc_index(gs->entities[i].name)]);
            else
                etex[i].loadFromFile(ENEMY_IMAGES[enemy_desc_index(gs->entities[i].name)]);
        }
    }

    MS ms;

    struct Snap { int hp, stamina; bool active; };
    Snap snap[MAX_ENTITIES] = {};
    float ecx[MAX_ENTITIES] = {}, ecy[MAX_ENTITIES] = {};
    for (int i = 0; i < gs->entity_count; ++i) {
        snap[i].hp      = gs->entities[i].hp;
        snap[i].stamina = gs->entities[i].stamina;
        snap[i].active  = gs->entities[i].active;
    }

    sf::Clock clk;
    while (window.isOpen()) {
        float dt = clk.restart().asSeconds();
        scy += 40.f * dt;
        if (scy >= (float)bg1t.getSize().y) scy = 0.f;

        if (gs->game_over) {
            if (ms.active) {
                ms.active   = false;
                ms.actor_id = -1;
                sem_post(&gs->action_ready);
            }
            break;
        }

        pthread_mutex_lock(&g_slot.mx);
        if (g_slot.pending && !gs->game_over) {
            // Force-reset ms regardless of its prior state so we never
            // silently drop a turn and leave the arbiter blocked on action_ready.
            ms.active     = true;
            ms.actor_id   = g_slot.actor_id;
            ms.phase      = g_slot.is_pickup ? PH_PICKUP : PH_MAIN;
            ms.main_sel   = 0; ms.tgt_cur = 0; ms.wpn_cur = 0; ms.lts_cur = 0;
            ms.pickup_wid = g_slot.pickup_wid;
            ms.pickup_sel = 0;
            build_enemies(gs, ms);
            g_slot.pending = false;
            // Unblock the listener so it can accept the next turn from the arbiter.
            pthread_cond_signal(&g_slot.cv_consumed);
        }
        pthread_mutex_unlock(&g_slot.mx);

        if (ms.active && !gs->game_over) {
            pthread_mutex_lock(&gs->state_mutex);
            int cur = gs->current_turn_entity;
            pthread_mutex_unlock(&gs->state_mutex);
            // Only invalidate the stale menu if game is still running.
            // If game_over is set, the top-of-loop break will handle cleanup.
            if (cur >= 0 && cur != ms.actor_id) {
                ms.active   = false;
                ms.actor_id = -1;
            }
        }

        if (ms.active) {
            build_enemies(gs, ms);
            if (ms.tgt_cur >= ms.enemy_cnt)
                ms.tgt_cur = ms.enemy_cnt > 0 ? ms.enemy_cnt - 1 : 0;
            if ((ms.phase == PH_TARGET || ms.phase == PH_WEAPON) && ms.enemy_cnt == 0)
                ms.phase = PH_MAIN;
        }

        for (int i = 0; i < gs->entity_count; ++i) {
            const EntityState& e = gs->entities[i];
            if (snap[i].active && e.hp < snap[i].hp)
                pop_spawn(ecx[i], ecy[i] - 20.f, snap[i].hp - e.hp, false);
            if (snap[i].active && e.stamina < snap[i].stamina)
                pop_spawn(ecx[i], ecy[i], snap[i].stamina - e.stamina, false, true);
            if (e.active && e.hp > snap[i].hp)
                pop_spawn(ecx[i], ecy[i] - 20.f, e.hp - snap[i].hp, true);
            snap[i].hp      = e.hp;
            snap[i].stamina = e.stamina;
            snap[i].active  = e.active;
        }

        sf::Event ev;
        while (window.pollEvent(ev)) {
            if (ev.type == sf::Event::Closed) {
                gs->game_over = true;
                sem_post(&gs->action_ready);
                sem_post(&gs->action_ready);
                window.close();
            }
            if (ms.active && ms.actor_id >= 0) {
                EntityAction act{};
                if (handle_event(ev, gs, ms, &act)) {
                    { ScopedLock lk(&gs->state_mutex); gs->pending_action = act; }
                    ms.active   = false;
                    ms.actor_id = -1;
                    sem_post(&gs->action_ready);
                }
            }
        }

        window.clear(sf::Color(5,5,15));
        bg1.setPosition(0.f, scy); window.draw(bg1);
        bg1.setPosition(0.f, scy - 720.f); window.draw(bg1);
        window.draw(bg2);

        pthread_mutex_lock(&gs->state_mutex);
        int aid = gs->current_turn_entity;
        pthread_mutex_unlock(&gs->state_mutex);
        int tid = -1;
        if (ms.active && ms.phase == PH_TARGET && ms.tgt_cur < ms.enemy_cnt)
            tid = ms.enemy_ids[ms.tgt_cur];

        // Helper lambdas to classify entities by side
        // Top side (EY): SP=ET_ENEMY, MP=P2 heroes (index >= g_p2_start)
        // Bot side (HY): SP=ET_PLAYER, MP=P1 heroes (index < g_p2_start)
        auto is_top = [&](int i) {
            return g_mp_mode ? (i >= g_p2_start) : (gs->entities[i].type == ET_ENEMY);
        };
        auto is_bot = [&](int i) {
            return g_mp_mode ? (i < g_p2_start) : (gs->entities[i].type == ET_PLAYER);
        };

        // --- Top arena (opposing side) ---
        {
            int total = 0;
            for (int i = 0; i < gs->entity_count; ++i) if (is_top(i)) total++;
            float sw, sh; SL::sz(total, sw, sh); int slot = 0;
            for (int i = 0; i < gs->entity_count; ++i) {
                if (!is_top(i)) continue;
                const EntityState& e = gs->entities[i];
                float cx = SL::cx(slot, total), cy = SL::EY;
                ecx[i] = cx; ecy[i] = cy;
                if (e.active) {
                    bool ia = (aid == e.id), it = (tid == e.id);
                    if (ia) {
                        sf::Color gc = g_mp_mode ? sf::Color(60,60,255,55) : sf::Color(255,60,60,55);
                        sf::CircleShape g(sw * .5f); g.setFillColor(gc);
                        g.setPosition(cx - sw * .5f, cy - sw * .5f); window.draw(g);
                        sf::Color ac = g_mp_mode ? sf::Color(80,180,255) : sf::Color(255,200,0);
                        txtc(window, font, "v", cx, cy - sh * .55f - 22.f, 18, ac);
                    }
                    if (it) {
                        sf::CircleShape g(sw * .54f); g.setFillColor(sf::Color(0,0,0,0));
                        g.setOutlineThickness(3.f); g.setOutlineColor(sf::Color(255,80,80,210));
                        g.setPosition(cx - sw * .54f, cy - sw * .54f); window.draw(g);
                    }
                    spr_c(window, etex[i], cx, cy, sw, sh);
                } else {
                    sf::RectangleShape t({sw * .35f, sh * .5f}); t.setPosition(cx - sw * .175f, cy - sh * .5f);
                    t.setFillColor(sf::Color(55,55,55,100)); window.draw(t);
                }
                sf::Color nc = e.active
                    ? (g_mp_mode ? sf::Color(160,200,255) : sf::Color(255,180,180))
                    : sf::Color(70,70,70);
                sf::Text nm(e.name, font, 10);
                nm.setFillColor(nc);
                nm.setPosition(cx - nm.getGlobalBounds().width / 2.f, cy + sh * .5f + 4.f); window.draw(nm);
                if (e.active) {
                    float bw = sw * .94f, by = cy + sh * .5f + 18.f;
                    bool hl = (tid == e.id || (aid == e.id));
                    sf::Color hpc = g_mp_mode ? sf::Color(50,80,200) : sf::Color(200,50,50);
                    bar(window, cx - bw / 2.f, by,        bw, 7.f, (float)e.hp / e.hp_max,
                        sf::Color(60,15,15), hpc, hl);
                    bar(window, cx - bw / 2.f, by + 10.f, bw, 5.f, (float)e.stamina / e.stamina_max,
                        sf::Color(15,40,60), sf::Color(50,180,220), hl);
                }
                slot++;
            }
        }

        // --- Bottom arena (player side) ---
        {
            int total = 0;
            for (int i = 0; i < gs->entity_count; ++i) if (is_bot(i)) total++;
            float sw, sh; SL::sz(total, sw, sh); int slot = 0;
            for (int i = 0; i < gs->entity_count; ++i) {
                if (!is_bot(i)) continue;
                const EntityState& e = gs->entities[i];
                float cx = SL::cx(slot, total), cy = SL::HY;
                ecx[i] = cx; ecy[i] = cy;
                int hidx = hero_desc_index(e.name);
                if (e.active) {
                    bool ia = (aid == e.id);
                    if (ia) {
                        // In MP, P1 active hero glows gold; P2 acting hero glows blue (shown on top arena)
                        sf::Color gc = sf::Color(80,255,80,55);
                        sf::CircleShape g(sw * .52f); g.setFillColor(gc);
                        g.setPosition(cx - sw * .52f, cy - sw * .52f); window.draw(g);
                        txtc(window, font, "^", cx, cy + sh * .55f + 8.f, 18, sf::Color(100,255,100));
                    }
                    spr_c(window, htex[hidx], cx, cy, sw, sh);
                } else {
                    sf::RectangleShape t({sw * .35f, sh * .5f}); t.setPosition(cx - sw * .175f, cy - sh * .5f);
                    t.setFillColor(sf::Color(40,40,75,100)); window.draw(t);
                }
                sf::Text nm(e.name, font, 10);
                nm.setFillColor(e.active ? sf::Color(180,255,180) : sf::Color(70,70,70));
                nm.setPosition(cx - nm.getGlobalBounds().width / 2.f, cy + sh * .5f + 4.f); window.draw(nm);
                if (e.active) {
                    float bw = sw * .94f, by = cy + sh * .5f + 18.f; bool hl = (aid == e.id);
                    bar(window, cx - bw / 2.f, by,        bw, 7.f, (float)e.hp / e.hp_max,
                        sf::Color(15,40,15), sf::Color(80,200,80), hl);
                    bar(window, cx - bw / 2.f, by + 10.f, bw, 5.f, (float)e.stamina / e.stamina_max,
                        sf::Color(15,40,60), sf::Color(50,180,220), hl);
                }
                slot++;
            }
        }

        // --- Left stat panel (opposing side: ENEMIES or PLAYER 2) ---
        {
            int rows = 0;
            for (int i = 0; i < gs->entity_count; ++i) if (is_top(i)) rows++;
            sf::Color panelEdge = g_mp_mode ? sf::Color(40,60,160) : sf::Color(80,40,40);
            panel(window, 8.f, 8.f, 283.f, rows * 90.f + 28.f, sf::Color(10,10,30,205), panelEdge, 1.5f);
            const char* panelHdr = g_mp_mode ? "PLAYER 2" : "ENEMIES";
            sf::Color hdrCol = g_mp_mode ? sf::Color(80,160,255) : sf::Color(220,80,80);
            txt(window, font, panelHdr, 14.f, 12.f, 13, hdrCol);
            int row = 0;
            for (int i = 0; i < gs->entity_count; ++i) {
                if (!is_top(i)) continue;
                draw_row(window, font, gs->entities[i], 14.f, 32.f + row * 90.f,
                    !g_mp_mode, aid == gs->entities[i].id, tid == gs->entities[i].id);
                row++;
            }
        }

        // --- Right stat panel (P1 heroes) ---
        {
            int rows = 0;
            for (int i = 0; i < gs->entity_count; ++i) if (is_bot(i)) rows++;
            const float px2 = 990.f;
            const char* p1hdr = g_mp_mode ? "PLAYER 1" : "HEROES";
            sf::Color p1edge  = g_mp_mode ? sf::Color(40,140,40) : sf::Color(40,80,40);
            panel(window, px2, 8.f, 283.f, rows * 90.f + 28.f, sf::Color(10,10,30,205), p1edge, 1.5f);
            txt(window, font, p1hdr, px2 + 6.f, 12.f, 13, sf::Color(100,220,100));
            int row = 0;
            for (int i = 0; i < gs->entity_count; ++i) {
                if (!is_bot(i)) continue;
                draw_row(window, font, gs->entities[i], px2 + 6.f, 32.f + row * 90.f,
                    false, aid == gs->entities[i].id, false);
                row++;
            }
        }

        // --- Centre top: kill or fallen counter ---
        {
            char buf[64];
            if (g_mp_mode) {
                int p2_fallen = 0, p2_total = 0;
                for (int i = 0; i < gs->entity_count; ++i) {
                    if (!is_top(i)) continue;
                    p2_total++;
                    if (!gs->entities[i].active) p2_fallen++;
                }
                snprintf(buf, sizeof(buf), "P2 fallen: %d / %d", p2_fallen, p2_total);
            } else {
                snprintf(buf, sizeof(buf), "Kills: %d / %d", gs->enemies_killed, ENEMIES_TO_WIN);
            }
            txtc(window, font, buf, 640.f, 9.f, 14, sf::Color(100,255,100));
        }

        if (ms.active && ms.actor_id >= 0) {
            const EntityState& actor = gs->entities[ms.actor_id];
            inv_strip(window, font, actor, 295.f, 388.f);
            draw_menu(window, font, gs, ms);
        } else {
            draw_log(window, font, gs, 295.f, 450.f, 690.f, 262.f);
        }

        for (auto& p : g_pop) {
            p.y += p.vy * dt; p.alpha -= 190.f * dt;
            if (p.alpha < 0) p.alpha = 0;
            sf::Text pt(p.txt, font, 19); sf::Color c = p.col; c.a = (sf::Uint8)p.alpha;
            pt.setFillColor(c); pt.setOutlineColor(sf::Color(0,0,0,c.a));
            pt.setOutlineThickness(1.5f); pt.setPosition(p.x, p.y); window.draw(pt);
        }
        g_pop.erase(std::remove_if(g_pop.begin(), g_pop.end(),
            [](const Popup& p) { return p.alpha <= 0.f; }), g_pop.end());

        window.display();
    }

    if (window.isOpen()) {
        bool won = gs->player_won;
        sf::Clock end_clk;
        const float END_TIMEOUT = 5.f;
        while (window.isOpen()) {
            float elapsed = end_clk.getElapsedTime().asSeconds();
            if (elapsed >= END_TIMEOUT) break;
            sf::Event ev2;
            while (window.pollEvent(ev2)) {
                if (ev2.type == sf::Event::Closed || ev2.type == sf::Event::KeyPressed) {
                    window.close(); break;
                }
            }
            if (!window.isOpen()) break;
            float remain = END_TIMEOUT - elapsed;
            window.clear(sf::Color(5,5,15));
            sf::RectangleShape ov({1280.f, 720.f}); ov.setFillColor(sf::Color(0,0,0,190)); window.draw(ov);

            const char* main_line;
            const char* sub_line;
            if (g_mp_mode) {
                main_line = won ? "PLAYER 1 WINS!" : "PLAYER 2 WINS!";
                sub_line  = won ? "Player 1's heroes prevail!" : "Player 2's heroes prevail!";
            } else {
                main_line = won ? "VICTORY!" : "DEFEAT...";
                sub_line  = won ? "Your heroes prevail!" : "All heroes have fallen.";
            }
            txtc(window, font, main_line, 640.f, 220.f, 72,
                 won ? sf::Color(255,215,0) : sf::Color(200,50,50));
            txtc(window, font, sub_line, 640.f, 330.f, 26, sf::Color(200,200,200));
            txtc(window, font, "Press any key to exit", 640.f, 390.f, 18, sf::Color(140,140,140));
            char cbuf[48]; snprintf(cbuf, sizeof(cbuf), "Closing in %.0f...", remain + 0.99f);
            txtc(window, font, cbuf, 640.f, 430.f, 15, sf::Color(120,120,120));
            window.display();
        }
        window.close();
    }

    gs->game_over = true;
    sem_post(&gs->action_ready);
    sem_post(&gs->turn_grant_hip);
    sem_post(&gs->turn_grant_hip);
    pthread_mutex_lock(&g_slot.mx);
    g_slot.pending = false;  // make listener's while(pending) exit
    pthread_cond_broadcast(&g_slot.cv);
    pthread_cond_broadcast(&g_slot.cv_consumed);
    pthread_mutex_unlock(&g_slot.mx);
    pthread_join(ltid, nullptr);
    pthread_mutex_destroy(&g_slot.mx);
    pthread_cond_destroy(&g_slot.cv);
    pthread_cond_destroy(&g_slot.cv_consumed);
    return nullptr;
}