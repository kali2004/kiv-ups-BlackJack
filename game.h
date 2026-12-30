
#ifndef GAME_H
#define GAME_H

#include <time.h>

#define MAX_SEATS 5
#define SHOE_SIZE 208

#define SHORT_DISCONNECT_TIMEOUT 30

typedef enum e_state {
    STATE_NOT_ALLOWED = 0,
    STATE_CONNECTED,
    STATE_LOBBY,
    STATE_IN_ROOM_WAITING,
    STATE_BETTING,
    STATE_WAITING_FOR_TURN,
    STATE_MY_TURN,
    STATE_COUNT
} State;

typedef enum e_event {
    EVENT_LOGIN = 0,
    EVENT_LIST_ROOMS,
    EVENT_JOIN_ROOM,
    EVENT_LEAVE_ROOM,
    EVENT_BET,
    EVENT_HIT,
    EVENT_STAND,
    
    EVENT_SRV_YOUR_TURN,
    EVENT_SRV_BUST,
    EVENT_SRV_NEW_ROUND,
    
    testing_jump,

    EVENTS_COUNT
} Event;

typedef enum {
    ROOM_WAITING_FOR_PLAYERS,
    ROOM_BETTING,
    ROOM_PLAYING,
    ROOM_STATE_COUNT
} Room_State;

// 1. Dopředná deklarace, aby Player věděl, že Room existuje
typedef struct Room Room;

typedef struct {
    int cards[12];
    int card_count;
} Hand;

// 2. Teď už Player může bezpečně použít Room *
typedef struct {
    int socket;
    int id;
    State state;
    char nickname[32];
    int balance;
    int current_bet;
    int surrender;
    Room *current_room; 
    Hand hand;
    int is_connected;        // 1 = online, 0 = vypadl (socket je -1)
    time_t disconnect_time;  // Čas, kdy spadlo spojení (pro odlišení krátkodobého vs dlouhodobého)
    time_t turn_deadline;
} Player;

// 3. Úplná definice struktury Room
typedef struct Room {
    int id;
    Player *seats[MAX_SEATS];
    int shoe[SHOE_SIZE];
    int shoe_top;
    Hand dealer_hand;
} Room;

void shuffle_shoe(Room *room);
int calculate_hand_value(Hand *hand);
void draw_card(Room *room, Hand *target_hand);
int place_bet(Player* player, int amount);
void play_dealer_turn(Room *room);
int evaluate_round(Room *room);
void format_hand(Hand *hand, char *out_buf, size_t buf_size, int hide_second_card);
void on_player_hit(Room *room, Player *p);
void advance_turn(Room *room, Player *current_player);
void on_player_leave(Player *p);
void broadcast_table_state(Room *room, int hide_dealer_card);
#endif