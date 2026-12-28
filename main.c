#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>     // pro close()
#include <sys/types.h>
#include <sys/socket.h> // pro socket(), bind(), listen(), accept()
#include <netinet/in.h> // pro struct sockaddr_in
#include <arpa/inet.h>  // pro inet_ntoa()
#include <poll.h>       // pro multiplexing funkcí poll()
#include "state.h"


#define BIND_ADDRESS "127.0.0.1"
#define BIND_PORT 10000

#define MAX_CLIENTS 16
#define BUFFER_SIZE 256

#define MAX_ROOMS 5
Room rooms[MAX_ROOMS];

typedef struct {
    Player player;
    char rx_buffer[BUFFER_SIZE]; // Přijímací buffer pro TCP stream
    int rx_len;          // Aktuální délka data v bufferu
} ClientConnection;

static int next_player_id = 1;

void process_client_message(ClientConnection *client, char *msg) {
    printf("DEBUG: Prijat kompletni radek -> [%s]\n", msg);
    printf("Prijato od klienta (stav %s): %s\n", state_str[client->player.state], msg);

    Event ev = EVENTS_COUNT; // Neplatná událost jako výchozí

    char player_msg[256];

    // 1. Jednoduchý parser textu na události (Event)
    if (strncmp(msg, "LOGIN|", 6) == 0) {
        ev = EVENT_LOGIN;
        // Můžeš si rovnou vytáhnout jméno za svislítkem:
        char *nickname = msg + 6;
        strncpy(client->player.nickname, nickname, sizeof(client->player.nickname) - 1);

        char login_resp[64];
        snprintf(login_resp, sizeof(login_resp), "OK|LOGGED_IN|%d\n", client->player.id);
        send(client->player.socket, login_resp, strlen(login_resp), 0);
    } 
    else if (strcmp(msg, "LIST") == 0) {
        ev = EVENT_LIST_ROOMS;
    
        // Sestavíme zprávu pro klienta se seznamem místností
        char response[256] = "ROOMS";
        char temp[32];
        
        for (int i = 0; i < MAX_ROOMS; i++) {
            // Spočítáme, kolik lidí sedí v místnosti
            int players_count = 0;
            for (int s = 0; s < MAX_SEATS; s++) {
                if (rooms[i].seats[s] != NULL) players_count++;
            }
            
            // Připojíme info ve tvaru "|ID:pocet_hracu"
            snprintf(temp, sizeof(temp), "|Mistnost%d:%d/%d", rooms[i].id, players_count, MAX_SEATS);
            strcat(response, temp);
        }
        strcat(response, "\n");
        
        // Pošleme odpověď klientovi
        send(client->player.socket, response, strlen(response), 0);
    } 
    else if (strncmp(msg, "JOIN|", 5) == 0) {
        ev = EVENT_JOIN_ROOM;
        int room_id = atoi(msg + 5); // Vytáhneme číslo místnosti za JOIN|
        
        int joined = 0;
        for (int r = 0; r < MAX_ROOMS; r++) {
            if (rooms[r].id == room_id) {
                for (int s = 0; s < MAX_SEATS; s++) {
                    if (rooms[r].seats[s] == NULL) {
                        rooms[r].seats[s] = &client->player; // Posadíme hráče ke stolu
                        client->player.current_room = &rooms[r]; // Uložíme odkaz na stůl!
                        broadcast_table_state(client->player.current_room, 1);
                        joined = 1;
                        break;
                    }
                }
                break;
            }
        }
        
        if (joined) {
            send(client->player.socket, "OK|JOINED\n", 10, 0);
        } else {
            send(client->player.socket, "ERR|Room full or not found\n", 27, 0);
        }
    } 
    else if (strncmp(msg, "BET|", 4) == 0) {
        int amount = atoi(msg + 4);
    
        // 1. First verify the player is actually in STATE_BETTING
        if (allowed_transition(client->player.state, EVENT_BET) == STATE_NOT_ALLOWED) {
            char err_msg[128];
            snprintf(err_msg, sizeof(err_msg),
                    "ERR|Nepovolena akce v tomto stavu, stav: %s\n",
                    state_str[client->player.state]);
            send(client->player.socket, err_msg, strlen(err_msg), 0);
            return;
        }
        if (client->player.current_room == NULL) {
            send(client->player.socket, "ERR|Not in a room\n", 18, 0);
            return;
        }
        
        if (place_bet(&client->player, amount)) {
            on_player_bet(client->player.current_room, &client->player, amount);
        } else {
            send(client->player.socket, "ERR|Invalid bet\n", 16, 0);
        }
        return;
    } 
    else if (strcmp(msg, "HIT") == 0) {
        ev = EVENT_HIT;

        on_player_hit(client->player.current_room,&client->player);
        broadcast_table_state(client->player.current_room, 1);
    } 
    else if (strcmp(msg, "DOUBLE") == 0) {
        if (client->player.state != STATE_MY_TURN) {
            const char *err = "ERR|Nejsi na tahu\n";
            send(client->player.socket, err, strlen(err), 0);
            return;
        }
        if (client->player.hand.card_count != 2 || client->player.balance < client->player.current_bet) {
            const char *err = "ERR|Nelze zdvojnasobit\n";
            send(client->player.socket, err, strlen(err), 0);
            return;
        }

        client->player.balance -= client->player.current_bet;
        client->player.current_bet *= 2;

        on_player_hit(client->player.current_room, &client->player);

        // Pokud hráč nepřetáhl (on_player_hit ho už možná sám přepnul na WAITING_FOR_TURN a zavolal advance_turn)
        if (client->player.state == STATE_MY_TURN) {
            process_player_event(&client->player, EVENT_STAND);
            advance_turn(client->player.current_room, &client->player);
        }
    }
    else if (strcmp(msg, "STAND") == 0) {
        ev = EVENT_STAND;

        advance_turn(client->player.current_room, &client->player);
        broadcast_table_state(client->player.current_room, 1);
    } 
    else if (strcmp(msg, "SURRENDER") == 0) {
        if (client->player.hand.card_count != 2) {
            // Pošli ERR|Nelze vzdat po dalsi karte
            return;
        }
        client->player.balance += client->player.current_bet / 2;
        client->player.current_bet = 0;
        client->player.surrender = 1;

        process_player_event(&client->player, EVENT_STAND);
        advance_turn(client->player.current_room, &client->player);
    }
    else if (strcmp(msg, "LEAVE") == 0) {
        ev = EVENT_LEAVE_ROOM;   
        
        // uložit si místnost na poslání změny všem uživatelům v místnosti
        Room *room = client->player.current_room;
        on_player_leave(&client->player);

        if (room != NULL) {
            broadcast_table_state(room, 1);
        }
    }

    // Pokud uživatel poslal něco neznámého
    if (ev == EVENTS_COUNT) {
        send(client->player.socket, "ERR|Neplatny prikaz\n", 20, 0);
        return;
    }

    // 2. Ověření přes náš stavový automat (tabulku přechodů)
    State next_state = allowed_transition(client->player.state, ev);

    if (next_state != STATE_NOT_ALLOWED) {
        // Přechod je platný! Změníme stav klienta.
        client->player.state = next_state;
        send(client->player.socket, "OK\n", 3, 0);
        printf("Hrac %s presel do stavu: %s\n", client->player.nickname, state_str[client->player.state]);
    } else {
        // Neplatný stav pro tuto akci (např. poslal HIT, ale je v LOBBY)
        // Zadání vyžaduje řešení nevalidních zpráv a případné odpojení[cite: 3]
        char err_msg[128];
        snprintf(err_msg, sizeof(err_msg),
                "ERR|Nepovolena akce v tomto stavu, stav: %s\n",
                state_str[client->player.state]);
        send(client->player.socket, err_msg, strlen(err_msg), 0);
        printf(err_msg);
    }
}

int main(int, char**) {

    srand(time(NULL));
    // vytvorime socket (pozadame system o jeho vytvreni)
    // AF_INET = IPv4, SOCK_STREAM = TCP (streamovane sluzby), 0 = vychozi protokol
    int skt = socket(AF_INET, SOCK_STREAM, 0);
    if (skt < 0) {
        perror("socket");
        exit(EXIT_FAILURE);
    }

    // pripravime strukturu s adresou, na ktere chceme naslouchat
    struct sockaddr_in addr;
    addr.sin_family = AF_INET;
    addr.sin_port = htons(BIND_PORT); // htons = host to network short (prevedeni portu do sitove endianity - big-endian)
    // inet_pton = prevedeni IP adresy z textove podoby do binarni podoby
    if (inet_pton(AF_INET, BIND_ADDRESS, &addr.sin_addr) <= 0) {
        perror("inet_pton");
        exit(EXIT_FAILURE);
    }

    int optval = 1;
    // nastaveni socketu, aby se po zavreni socketu uvolnila adresa a port, na kterych naslouchal (jinak by se muselo pockat, nez by je system uvolnil)
    if (setsockopt(skt, SOL_SOCKET, SO_REUSEADDR, &optval, sizeof(optval)) < 0) {
        perror("setsockopt");
        exit(EXIT_FAILURE);
    }

    // priradime socketu adresu, na ktere chceme naslouchat
    // pozor, jeste neposlouchame, tady jen "svazeme" socket s adresou
    if (bind(skt, (struct sockaddr*)&addr, sizeof(addr)) < 0) {
        perror("bind");
        exit(EXIT_FAILURE);
    }

    // zacneme naslouchat na socketu, ktery jsme si vytvorili a svazali s adresou
    // toto vytvori i frontu prichozich spojeni (druhy parametr, zde 5) - kolik spojeni muze cekat, nez je server ochoten je prijmout (accept)
    if (listen(skt, 5) < 0) {
        perror("listen");
        exit(EXIT_FAILURE);
    }

    printf("Listening on %s:%d\n", BIND_ADDRESS, BIND_PORT);

    struct pollfd fds[MAX_CLIENTS];
    ClientConnection clients[MAX_CLIENTS];

    for (int i = 0; i < 16; i++) {
        fds[i].fd = -1; // oznacime jako nepouzite
        clients[i].player.socket = -1;
        clients[i].player.state = STATE_CONNECTED;
    }

    // na zacatku mame jen server socket, ktery naslouchá na prichozí spojeni
    int nfds = 1;
    fds[0].fd = skt;
    fds[0].events = POLLIN;

    // Inicializace místností
    memset(rooms, 0, sizeof(rooms));
    memset(clients, 0, sizeof(clients));

    for (int i = 0; i < MAX_ROOMS; i++) {
        rooms[i].id = i + 1;
        rooms[i].shoe_top = 0;
        rooms[i].dealer_hand.card_count = 0;
        // Vynulujeme sedadla
        for (int s = 0; s < MAX_SEATS; s++) {
            rooms[i].seats[s] = NULL;
        }
        
        shuffle_shoe(&rooms[i]);
    }

    while (1) {

        int ret = poll(fds, nfds, 1000);

        if (ret < 0) {
            perror("poll");
            exit(EXIT_FAILURE);
        }

        // --- KONTROLA ČASOVAČŮ (Běží každou sekundu, i když nikdo nic nepošle) ---
        time_t current_time = time(NULL);

        for (int i = 0; i < nfds; i++) {
            if (fds[i].fd == skt) continue; // Přeskočíme serverový socket

            // Zkontrolujeme, zda je hráč na tahu a zda mu vypršel čas
            if (clients[i].player.state == STATE_MY_TURN && clients[i].player.turn_deadline > 0) {
                if (current_time >= clients[i].player.turn_deadline) {
                    printf("Čas vypršel pro hráče %s! Automaticky provádím STAND.\n", clients[i].player.nickname);
                    
                    // Oznámíme klientovi, že vypršel čas
                    send(clients[i].player.socket, "ERR|Turn timeout - automatic STAND\n", 34, 0);

                    // Vynulujeme deadline, ať se to neopakuje
                    clients[i].player.turn_deadline = 0;

                    // Simulujeme příkaz STAND (nebo zavoláš stejnou logiku jako když pošle STAND)
                    // Zde změníš jeho stav a posuneš hru dál na dalšího hráče / dealera
                    clients[i].player.state = STATE_WAITING_FOR_TURN;
                    
                    // TODO: Zde zavolej funkci pro posunutí tahu na dalšího hráče v místnosti
                }
            }
        }
        for (int i = 0; i < nfds; i++) {
            if (fds[i].revents & POLLIN) {
                
                // 1. NOVÉ SPOJENÍ (Serverový socket)
                if (fds[i].fd == skt) {
                    int client_skt = accept(skt, NULL, NULL);
                    if (client_skt >= 0) {
                        printf("DEBUG: Novy klient pripojen na socketu %d\n", client_skt);
                        int inserted = 0;
                        for (int j = 0; j < MAX_CLIENTS; j++) {
                            if (fds[j].fd == -1) {
                                //vynulovat client celého
                                memset(&clients[nfds], 0, sizeof(ClientConnection));

                                fds[j].fd = client_skt;
                                fds[j].events = POLLIN;
                                printf("DEBUG: Novy klient pripojen na indexu %d (socket %d)\n", nfds, client_skt);
                                nfds++;
                                
                                clients[j].player.socket = client_skt;
                                clients[j].player.id = next_player_id++;
                                clients[j].player.state = STATE_CONNECTED;
                                clients[j].player.balance = 1000;
                                clients[j].rx_len = 0; // Vždy vynulovat délku bufferu!
                                memset(clients[j].rx_buffer, 0, BUFFER_SIZE);
                                memset(clients[j].player.nickname, 0, sizeof(clients[j].player.nickname));
                                
                                inserted = 1;
                                break;
                            }
                        }
                        if (!inserted) {
                            close(client_skt); // Plno, odmítneme
                        }
                    }
                } 
                // 2. DATA OD EXISTUJÍCÍHO KLIENTA (Správně odděleno v else)
                else {
                    char temp_buf[64];
                    int bytes_read = recv(fds[i].fd, temp_buf, sizeof(temp_buf) - 1, 0);
                    
                    if (bytes_read <= 0) {
                        printf("Client disconnected (socket %d)\n", fds[i].fd);
                        close(fds[i].fd);
                        fds[i].fd = -1;
                        clients[i].player.socket = -1;
                    } 
                    else {
                        // Kontrola přetečení bufferu
                        if (clients[i].rx_len + bytes_read < BUFFER_SIZE - 1) {
                            memcpy(clients[i].rx_buffer + clients[i].rx_len, temp_buf, bytes_read);
                            clients[i].rx_len += bytes_read;
                            clients[i].rx_buffer[clients[i].rx_len] = '\0';
                        } else {
                            // Buffer přetekl - odpojíme POUZE tohoto klienta, server neukončujeme!
                            close(fds[i].fd);
                            fds[i].fd = -1;
                            clients[i].player.socket = -1;
                            continue; // Přeskočíme zbytek pro tohoto klienta
                        }

                        char *newline_pos;
                        while ((newline_pos = strchr(clients[i].rx_buffer, '\n')) != NULL) {
                            *newline_pos = '\0';
                            
                            process_client_message(&clients[i], clients[i].rx_buffer);

                            int remainder_len = clients[i].rx_len - (newline_pos - clients[i].rx_buffer + 1);
                            if (remainder_len > 0) {
                                memmove(clients[i].rx_buffer, newline_pos + 1, remainder_len);
                            }
                            clients[i].rx_len = remainder_len;
                            clients[i].rx_buffer[clients[i].rx_len] = '\0';
                        }
                    }
                }
            }
        }
    }

    close(skt);

    return 0;
}
