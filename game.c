
#include <stdio.h>   
#include <stdlib.h>
#include "game.h"
#include <string.h>
#include "state.h"
void shuffle_shoe(Room *room) {
    
    // fill the shoe with cards
    for (int i = 0; i < SHOE_SIZE; i++) {
        room->shoe[i] = i % 52;
    }

    // Fisher-Yates shuffle
    for (int i = SHOE_SIZE - 1; i > 0; i--) {
        int j = rand() % (i + 1); // Random index from 0 to i
        
        // Swap shoe[i] and shoe[j]
        int temp = room->shoe[i];
        room->shoe[i] = room->shoe[j];
        room->shoe[j] = temp;
    }

    room->shoe_top = 0;
}


int calculate_hand_value(Hand *hand) {
    int total = 0;
    int aces = 0;

    for (int i = 0; i < hand->card_count; i++) {
        int rank = (hand->cards[i] % 52) % 13;

        if (rank <= 8) {
            total += rank + 2; // Index 0 -> 2, Index 1 -> 3, ..., Index 8 -> 10
        } else if (rank <= 11) {
            total += 10;       // J, Q, K
        } else {
            total += 11;       // Ace
            aces++;
        }
    }

    while (total > 21 && aces > 0) {
        total -= 10;
        aces--;
    }

    return total;
}

void draw_card(Room *room, Hand *target_hand) {

    // Reshuffle automatically if less than 30 cards remain in the shoe
    if (room->shoe_top >= SHOE_SIZE - 30) {
        shuffle_shoe(room);
    }

    if (target_hand->card_count < 12) {
        target_hand->cards[target_hand->card_count] = room->shoe[room->shoe_top];
        target_hand->card_count++;
        room->shoe_top++;
    }
}

int is_blackjack(Hand *hand){
    if (hand->card_count == 2 && calculate_hand_value(hand) == 21){
        return 1;
    }
    return 0;
}

int place_bet(Player* player,int amount){
    if (amount > 0 && amount <= player->balance){
        player->balance -= amount;
        player->current_bet = amount;
        return 1;
    }
    return 0;
}

void play_dealer_turn(Room *room){
    while (calculate_hand_value(&room->dealer_hand) < 17){
        draw_card(room, &room->dealer_hand);
        printf("%i \n", calculate_hand_value(&room->dealer_hand));
    }
}

int evaluate_round(Room *room){

    play_dealer_turn(room);
    int dealer_total = calculate_hand_value(&room->dealer_hand);
    int dealer_is_bj = is_blackjack(&room->dealer_hand);

    for(int i = 0; i < MAX_SEATS; i++){
        Player* player = room->seats[i];
        if (player == NULL){
            continue;
        }
        

        if(player->current_bet <= 0 || player->surrender){
            player->surrender = 0;
            continue;
        }

        int player_total = calculate_hand_value(&player->hand);
        int player_is_bj = is_blackjack(&player->hand);

       if (player_is_bj && !dealer_is_bj) {
            player->balance += player->current_bet + (player->current_bet * 3) / 2;
        }
        else if (player_total > 21) {
            // Prohra - přetáhl
        }
        else if (dealer_total > 21 || player_total > dealer_total) {
            player->balance += player->current_bet * 2;
        }
        else if (player_total == dealer_total) {
            player->balance += player->current_bet;
        }
        else {
            // Prohra - dealer má víc
        }

        player->current_bet = 0;
    }

    room->dealer_hand.card_count = 0;

    return 0;
}


void format_hand(Hand *hand, char *out_buf, size_t buf_size, int hide_second_card) {
    out_buf[0] = '\0';
    char temp[16];

    const char suits[] = {'H', 'D', 'C', 'S'};
    const char *ranks[] = {"2", "3", "4", "5", "6", "7", "8", "9", "10", "J", "Q", "K", "A"};

    for (int i = 0; i < hand->card_count; i++) {
        if (i > 0) {
            strncat(out_buf, ",", buf_size - strlen(out_buf) - 1);
        }
        // Hide dealer's second card (hole card) during active player turns
        if (hide_second_card && i == 1) {
            strncat(out_buf, "?", buf_size - strlen(out_buf) - 1);
            break;
        }


        int card_52 = hand->cards[i] % 52; // Normalize in case of multi-deck shoe
        int suit_idx = card_52 / 13;
        int rank_idx = card_52 % 13;

        // Formats as e.g. "10H" or "AS"
        snprintf(temp, sizeof(temp), "%s%c", ranks[rank_idx], suits[suit_idx]);
        strncat(out_buf, temp, buf_size - strlen(out_buf) - 1);
    }

    if (!hide_second_card) {
        int val = calculate_hand_value(hand);
        snprintf(temp, sizeof(temp), " (%d)", val);
        strncat(out_buf, temp, buf_size - strlen(out_buf) - 1);
    }
}

void on_player_hit(Room *room, Player *p) {
    draw_card(room, &p->hand);

    char player_str[64];
    char dealer_str[64];
    format_hand(&p->hand, player_str, sizeof(player_str), 0);
    format_hand(&room->dealer_hand, dealer_str, sizeof(dealer_str), 1);

    int total = calculate_hand_value(&p->hand);
    char msg[256];

    if (total > 21) {
        // 1. Player busted -> end turn immediately
        process_player_event(p, EVENT_SRV_BUST);
        p->turn_deadline = 0;

        snprintf(msg, sizeof(msg), "BUST|YOUR_CARDS:%s|DEALER:%s\n", player_str, dealer_str);
        send_to_client(p, msg);
        broadcast_table_state(room, 0);

        advance_turn(room, p);
    } 
    else if (total == 21) {
        // 2. Player hit 21 -> no reason to hit again, auto-stand
        process_player_event(p, EVENT_STAND);
        p->turn_deadline = 0;

        snprintf(msg, sizeof(msg), "HIT_21|YOUR_CARDS:%s|DEALER:%s\n", player_str, dealer_str);
        send_to_client(p, msg);

        advance_turn(room, p);
    } 
    else {
        // 3. Under 21 -> player stays in STATE_MY_TURN and resets their turn timer
        p->turn_deadline = time(NULL) + 60;

        snprintf(msg, sizeof(msg), "HIT_OK|YOUR_CARDS:%s|DEALER:%s\n", player_str, dealer_str);
        send_to_client(p, msg);
        broadcast_table_state(room, 1);
    }
}

void advance_turn(Room *room, Player *current_player) {
    // Najdeme index aktuálního hráče a hledáme dalšího za ním,
    // který má sázku a ještě nemá 21 / Blackjack
    int next_idx = -1;
    int found_current = 0;

    for (int i = 0; i < MAX_SEATS; i++) {
        if (room->seats[i] == current_player) {
            found_current = 1;
            continue;
        }
        if (found_current && room->seats[i] != NULL) {
            Player *candidate = room->seats[i];
            if (candidate->current_bet <= 0) {
                continue;
            }
            if (calculate_hand_value(&candidate->hand) >= 21) {
                // Hráč už má Blackjack / 21 -> přeskočíme ho
                continue;
            }
            next_idx = i;
            break;
        }
    }

    if (next_idx != -1) {
        // Našli jsme dalšího hráče u stolu -> předáme mu tah
        Player *next_p = room->seats[next_idx];
        process_player_event(next_p, EVENT_SRV_YOUR_TURN);
        send_to_client(next_p, "YOUR_TURN\n");
        broadcast_table_state(room, 1);
    } else {
        // Žádný další hráč už není! Hraje dealer a vyhodnocuje se kolo.
        play_dealer_turn(room);

        char dealer_full_str[64];
        // 0 na konci -> teď už ukážeme VŠECHNY karty dealera i se součtem!
        format_hand(&room->dealer_hand, dealer_full_str, sizeof(dealer_full_str), 0);

        // Vyhodnotíme výhry/prohry
        evaluate_round(room);

        // Rozešleme finální stav stolu (dealer i všichni hráči ještě mají své karty)
        broadcast_table_state(room, 0);

        for (int i = 0; i < MAX_SEATS; i++) {
            Player *p_seat = room->seats[i];
            if (p_seat != NULL) {
                char player_str[64];
                format_hand(&p_seat->hand, player_str, sizeof(player_str), 0);

                char end_msg[256];
                snprintf(end_msg, sizeof(end_msg),
                         "ROUND_END|YOUR_CARDS:%s|DEALER_FULL:%s|BALANCE:%d\n",
                         player_str, dealer_full_str, p_seat->balance);
                send_to_client(p_seat, end_msg);

                p_seat->hand.card_count = 0;
                p_seat->current_bet = 0;
                p_seat->surrender = 0;
                // Přesuneme hráče zpět do stavu sázení na další kolo
                process_player_event(p_seat, EVENT_SRV_NEW_ROUND);
            }
        }
        room->dealer_hand.card_count = 0;
    }
}

void on_player_leave(Player *p) {
    Room *room = p->current_room;
    if (room == NULL) {
        return; // Player is not in any room
    }

    State previous_state = p->state;

    // 1. Remove player from the room's seats by comparing pointer addresses
    for (int i = 0; i < MAX_SEATS; i++) {
        if (room->seats[i] == p) {
            room->seats[i] = NULL;
            break;
        }
    }

    // 2. Clean up player's table-specific state
    p->current_room = NULL;
    p->current_bet = 0;
    p->hand.card_count = 0;
    p->turn_deadline = 0;
    process_player_event(p, EVENT_LEAVE_ROOM); // Transitions back to STATE_LOBBY

    // 3. Prevent the table from freezing if they left mid-round
    if (previous_state == STATE_MY_TURN) {
        // It was their turn; pass the turn to the next player or dealer
        advance_turn(room, p);
    } else if (previous_state == STATE_BETTING) {
        // Everyone else might have already bet; check if the round can start now
        if (all_players_have_bet(room)) {
            deal_initial_cards(room);
            Player *first = get_first_player_on_turn(room);
            if (first != NULL) {
                process_player_event(first, EVENT_SRV_YOUR_TURN);
                first->turn_deadline = time(NULL) + 60;
                send_to_client(first, "YOUR_TURN\n");
            }
        }
    }
    broadcast_table_state(room, 1);
}


void print_all_cards(Room *room){

    int i;
    for(i = 0; i < 208; i++){
        printf("card: %d\n", room->shoe[i]);
    }
}

void broadcast_table_state(Room *room, int hide_dealer_card) {
    char msg[1024];
    char dealer_str[64];
    
    // Zformátujeme ruku dealera (1 = druhá karta skrytá, 0 = vše odkryté)
    format_hand(&room->dealer_hand, dealer_str, sizeof(dealer_str), hide_dealer_card);
    
    // Odstraníme případný součet ze závorky nebo necháme jak máš ve format_hand
    snprintf(msg, sizeof(msg), "TABLE|DEALER:%s", dealer_str);

    // Přidáme všechna obsazená sedadla
    for (int i = 0; i < MAX_SEATS; i++) {
        Player *p = room->seats[i];
        if (p != NULL) {
            char cards_str[64];
            format_hand(&p->hand, cards_str, sizeof(cards_str), 0);

            int total = calculate_hand_value(&p->hand);
            char seat_buf[192];
            char seat_state[64];
            if (p->is_connected) {
                snprintf(seat_state, sizeof(seat_state), "%s", state_str[p->state]);
            } else {
                snprintf(seat_state, sizeof(seat_state), "%s_OFFLINE", state_str[p->state]);
            }

            snprintf(seat_buf, sizeof(seat_buf), "|SEAT%d:%d:%s:%s:%d:%d:%s",
                i,
                p->id,
                p->nickname,
                (p->hand.card_count > 0) ? cards_str : "-",
                total,
                p->current_bet,
                seat_state);
            strncat(msg, seat_buf, sizeof(msg) - strlen(msg) - 2);
        }
    }

    strncat(msg, "\n", sizeof(msg) - strlen(msg) - 1);

    // Odešleme hotovou zprávu všem hráčům u tohoto stolu
    for (int i = 0; i < MAX_SEATS; i++) {
        if (room->seats[i] != NULL) {
            send_to_client(room->seats[i], msg);
        }
    }
}