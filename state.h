#pragma once

#ifndef STATE_H
#define STATE_H

#include "game.h"


#define STATES_COUNT STATE_COUNT
#define EVENTS_COUNT EVENTS_COUNT
#define ROOM_STATES_COUNT ROOM_STATE_COUNT

#define MAX_SEATS 8

typedef struct {
  State state;
  Player players[2];
} Game;

extern const char * const state_str[STATES_COUNT];
extern const char * const event_str[EVENTS_COUNT];


void print_states();
void print_state(State state);
State allowed_transition(State state, Event event);

void process_player_event(Player *p, Event ev);
int all_players_have_bet(Room* room);
Player* get_first_player_on_turn(Room *room);
void deal_initial_cards(Room *room);
void send_to_client(Player *p, const char *msg);
void on_player_bet(Room *room, Player *p, int amount);

#endif