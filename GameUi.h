#pragma once

#include "game_types.h"
#include <SFML/Graphics.hpp>

// Returns 0 = quit, 1 = single player, 2 = multiplayer
int run_mode_screen(sf::Font& font);

// Single-player hero selection (unchanged behaviour)
int run_selection_screen(sf::Font& font);

// Multiplayer: select heroes for one human player (player_label = "Player 1" / "Player 2")
int run_selection_screen_for(sf::Font& font, const char* player_label,
                             bool selected_out[4]);

// Tell the render thread whether we are in MP mode so it can draw P2 side correctly
void set_mp_mode(bool mp);
// Tell the render thread the P1 count and where P2 entities start
void set_mp_config(int p1_count, int p2_start);

void* render_thread_fn(void* arg);