#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/socket.h> // pro send()
#include "game.h"
#include "state.h"

// Definice textových popisků pro stavy
const char * const state_str[STATES_COUNT] = {
    [STATE_NOT_ALLOWED]      = "NOT_ALLOWED",
    [STATE_CONNECTED]        = "CONNECTED",
    [STATE_LOBBY]            = "LOBBY",
    [STATE_IN_ROOM_WAITING]  = "IN_ROOM_WAITING",
    [STATE_BETTING]          = "BETTING",
    [STATE_WAITING_FOR_TURN] = "WAITING_FOR_TURN",
    [STATE_MY_TURN]          = "MY_TURN"
};

// Definice textových popisků pro události
const char * const event_str[EVENTS_COUNT] = {
    [EVENT_LOGIN]          = "LOGIN",
    [EVENT_LIST_ROOMS]     = "LIST_ROOMS",
    [EVENT_JOIN_ROOM]      = "JOIN_ROOM",
    [EVENT_LEAVE_ROOM]     = "LEAVE_ROOM",
    [EVENT_BET]            = "BET",
    [EVENT_HIT]            = "HIT",
    [EVENT_STAND]          = "STAND",
    [EVENT_SRV_YOUR_TURN]  = "SRV_YOUR_TURN",
    [EVENT_SRV_BUST]       = "SRV_BUST",
    [EVENT_SRV_NEW_ROUND]  = "SRV_NEW_ROUND",
    [testing_jump]         = "test"
};

// Tabulka přechodů (nevypsané kombinace jsou automaticky 0 / STATE_NOT_ALLOWED)
State transitions[STATES_COUNT][EVENTS_COUNT] = {
    [STATE_CONNECTED][EVENT_LOGIN]                     = STATE_LOBBY,

    [STATE_LOBBY][EVENT_LIST_ROOMS]                    = STATE_LOBBY,
    [STATE_LOBBY][EVENT_JOIN_ROOM]                     = STATE_BETTING,

    [STATE_IN_ROOM_WAITING][EVENT_LEAVE_ROOM]          = STATE_LOBBY,

    [STATE_BETTING][EVENT_BET]                         = STATE_WAITING_FOR_TURN,
    [STATE_BETTING][EVENT_LEAVE_ROOM]                  = STATE_LOBBY,

    [STATE_WAITING_FOR_TURN][EVENT_SRV_YOUR_TURN]      = STATE_MY_TURN,
    [STATE_WAITING_FOR_TURN][EVENT_SRV_NEW_ROUND]      = STATE_BETTING,
    [STATE_WAITING_FOR_TURN][EVENT_LEAVE_ROOM]         = STATE_LOBBY,

    [STATE_MY_TURN][EVENT_HIT]                         = STATE_MY_TURN,
    [STATE_MY_TURN][EVENT_STAND]                       = STATE_WAITING_FOR_TURN,
    [STATE_MY_TURN][EVENT_SRV_BUST]                    = STATE_WAITING_FOR_TURN,
    [STATE_MY_TURN][EVENT_LEAVE_ROOM]                  = STATE_LOBBY,
    [STATE_MY_TURN][EVENT_SRV_NEW_ROUND]               = STATE_BETTING,

    [STATE_CONNECTED][testing_jump]                    = STATE_BETTING,
};

void print_states() {
    for (int i = 0; i < STATES_COUNT; i++) {
        printf("State: %s(%d)\n", state_str[i], i);
    }
}

void print_state(State state) {
    if (state >= 0 && state < STATES_COUNT) {
        printf("%s\n", state_str[state]);
    } else {
        printf("UNKNOWN\n");
    }
}

State allowed_transition(State state, Event event) {
    if (state < 0 || state >= STATES_COUNT || event < 0 || event >= EVENTS_COUNT) {
        return STATE_NOT_ALLOWED;
    }
    return transitions[state][event];
}

// Pomocná funkce pro změnu stavu hráče a logování
void process_player_event(Player *p, Event ev) {
    State next = allowed_transition(p->state, ev);
    if (next != STATE_NOT_ALLOWED) {
        p->state = next;
    }
}

// Zjištění, zda všichni hráči u stolu už vsadili
int all_players_have_bet(Room* room) {
    int players_found = 0;
    for (int i = 0; i < MAX_SEATS; i++) {
        if (room->seats[i] == NULL) {
            continue;
        }
        players_found++;
        if (room->seats[i]->current_bet == 0) {
            return 0; // Našli jsme hráče, který ještě nevsadil
        }
    }
    return players_found > 0; // Vrací 1 jen pokud tu nějaký hráč vůbec je a vsadil
}

// Vrátí prvního hráče na tahu (hledá od začátku stolu)
Player* get_first_player_on_turn(Room *room) {
    for (int i = 0; i < MAX_SEATS; i++) {
        if (room->seats[i] != NULL) {
            return room->seats[i];
        }
    }
    return NULL;
}

// Rozdání počátečních karet pro všechny hráče u stolu a dealerovi
void deal_initial_cards(Room *room) {
    // Každému hráči rozdáme 2 karty
    for (int i = 0; i < MAX_SEATS; i++) {
        if (room->seats[i] != NULL) {
            room->seats[i]->hand.card_count = 0;
            draw_card(room, &room->seats[i]->hand);
            draw_card(room, &room->seats[i]->hand);

            char msg[64];
            snprintf(msg, sizeof(msg), "your card total:%d\n", calculate_hand_value(&room->seats[i]->hand));
            send(room->seats[i]->socket, msg, strlen(msg), 0);
        }
    }
    // Dealerovi také 2 karty
    
    draw_card(room, &room->dealer_hand);
    draw_card(room, &room->dealer_hand);

    broadcast_table_state(room, 1);

    for (int i = 0; i < MAX_SEATS; i++) {
        Player *p = room->seats[i];
        if (p != NULL && p->current_bet > 0) {
            if (calculate_hand_value(&p->hand) == 21) {
                // Má Blackjack -> necháme ho ve WAITING_FOR_TURN a jdeme dál
                continue;
            }
            process_player_event(p, EVENT_SRV_YOUR_TURN); // -> STATE_MY_TURN
            broadcast_table_state(room, 1);
            return; // Důležité: na tahu je jen JEDEN hráč!
        }
    }
    // Pokud měli všichni Blackjack (nebo nikdo nezbyl), rovnou hraje dealer
    play_dealer_turn(room);
    evaluate_round(room);
    broadcast_table_state(room, 0); 
}

// Odeslání zprávy klientovi přes socket
void send_to_client(Player *p, const char *msg) {
    if (p != NULL && p->socket >= 0) {
        send(p->socket, msg, strlen(msg), 0);
    }
}

void on_player_bet(Room *room, Player *p, int amount) {
    // Tady můžeš předem ověřit peníze, než změníš stav
    p->current_bet = amount;
    process_player_event(p, EVENT_BET);
    
    if (all_players_have_bet(room)) {
        deal_initial_cards(room);

        char dealer_str[64];
        // 1 na konci znamená, že druhou kartu dealera skryjeme -> např. "10,?"
        format_hand(&room->dealer_hand, dealer_str, sizeof(dealer_str), 1);

        // Rozeslat každému hráči u stolu jeho vlastní karty + kartu dealera
        for (int i = 0; i < MAX_SEATS; i++) {
            Player *p_seat = room->seats[i];
            if (p_seat != NULL) {
                char player_str[64];
                format_hand(&p_seat->hand, player_str, sizeof(player_str), 0);

                char msg[256];
                snprintf(msg, sizeof(msg), "DEAL|YOUR_CARDS:%s|DEALER:%s\n", player_str, dealer_str);
                send_to_client(p_seat, msg);
            }
        }

        // Teď vybereme prvního hráče a řekneme mu, že hraje
        int first_idx = -1;
        for (int i = 0; i < MAX_SEATS; i++) {
            Player *p_seat = room->seats[i];
            if (p_seat != NULL && p_seat->current_bet > 0) {
                if (calculate_hand_value(&p_seat->hand) >= 21) {
                    continue; // Má Blackjack -> přeskočíme ho!
                }
                first_idx = i;
                break;
            }
        }

        if (first_idx != -1) {
            Player *first_p = room->seats[first_idx];
            process_player_event(first_p, EVENT_SRV_YOUR_TURN);
            send_to_client(first_p, "YOUR_TURN\n");
            broadcast_table_state(room, 1);
        } else {
            // Všichni měli Blackjack -> rovnou hraje dealer
            advance_turn(room, NULL);
        }
    }
    else {
        // Ještě všichni nevsadili, tak pošleme potvrzení, že sázka přijata a čeká se
        send(p->socket, "OK|BET_ACCEPTED_WAITING\n", 25, 0);
    }
}