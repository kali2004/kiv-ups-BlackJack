#define _POSIX_C_SOURCE 200809L
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>     // pro close()
#include <sys/types.h>
#include <sys/socket.h> // pro socket(), bind(), listen(), accept()
#include <netinet/in.h> // pro struct sockaddr_in
#include <arpa/inet.h>  // pro inet_ntoa()
#include <poll.h>       // pro multiplexing funkcí poll()
#include <getopt.h>
#include <stdarg.h>
#include <time.h>
#include "state.h"

#define MAX_INVALID_MSGS 3

// Výchozí hodnoty, pokud uživatel nezadá parametry
static char bind_address[64] = "127.0.0.1";
static int bind_port = 10000;
static int max_clients = 16;   // +1 pro naslouchací socket serveru (fds[0])
static int max_rooms = 5;

#define BUFFER_SIZE 256

Room *rooms = NULL;

typedef struct {
    Player player;
    char rx_buffer[BUFFER_SIZE]; // Přijímací buffer pro TCP stream
    int rx_len;          // Aktuální délka data v bufferu
    int invalid_msg_count;
} ClientConnection;

static int next_player_id = 1;

static void log_event(const char *level, const char *fmt, ...) {
    time_t now = time(NULL);
    struct tm *t = localtime(&now);
    char time_buf[32];
    strftime(time_buf, sizeof(time_buf), "%Y-%m-%d %H:%M:%S", t);

    va_list args;

    // 1. Výpis na obrazovku (stdout)
    printf("[%s] [%s] ", time_buf, level);
    va_start(args, fmt);
    vprintf(fmt, args);
    va_end(args);
    printf("\n");

    // 2. Zápis do souboru server.log
    FILE *f = fopen("server.log", "a");
    if (f != NULL) {
        fprintf(f, "[%s] [%s] ", time_buf, level);
        va_start(args, fmt);
        vfprintf(f, fmt, args);
        va_end(args);
        fprintf(f, "\n");
        fclose(f);
    }
}

static void register_invalid_msg(int cur_idx, struct pollfd *fds, ClientConnection *client, const char *reason) {
    client->invalid_msg_count++;
    log_event("WARN", "Klient %s (id %d, socket %d): %s (%d/%d)",
          client->player.nickname[0] ? client->player.nickname : "?",
          client->player.id,
          client->player.socket,
          reason,
          client->invalid_msg_count,
          MAX_INVALID_MSGS);

    if (client->invalid_msg_count >= MAX_INVALID_MSGS) {
        const char *err = "ERR|Too many invalid messages, disconnecting.\n";
        send(client->player.socket, err, strlen(err), 0);

        Room *room = client->player.current_room;
        if (room != NULL) {
            on_player_leave(&client->player);
            broadcast_table_state(room, 1);
        }

        close(client->player.socket);
        fds[cur_idx].fd = -1;
        client->player.socket = -1;
        client->player.is_connected = 0;
        client->player.id = 0;
        client->player.current_room = NULL;
        client->invalid_msg_count = 0;
    } else {
        char err_msg[128];
        snprintf(err_msg, sizeof(err_msg), "ERR|%s\n", reason);
        send(client->player.socket, err_msg, strlen(err_msg), 0);
    }
}

void process_client_message(int cur_idx, struct pollfd *fds, ClientConnection *clients, int nfds, const char *msg) {

    ClientConnection *client = &clients[cur_idx];

    for (size_t k = 0; msg[k] != '\0'; k++) {
    unsigned char c = (unsigned char)msg[k];
    if (c < 32 || c > 126) {
        register_invalid_msg(cur_idx, fds, client, "Neplatne znaky ve zprave");
        return;
    }
}

    log_event("MSG", "Prijato od id %d (stav %s): %s",
          client->player.id, state_str[client->player.state], msg);

    Event ev = EVENTS_COUNT; // Neplatná událost jako výchozí

    // 1. Jednoduchý parser textu na události (Event)
    if (strncmp(msg, "LOGIN|", 6) == 0) {
        ev = EVENT_LOGIN;
        // Můžeš si rovnou vytáhnout jméno za svislítkem:
        const char *nickname = msg + 6;
        strncpy(client->player.nickname, nickname, sizeof(client->player.nickname) - 1);

        char login_resp[64];
        snprintf(login_resp, sizeof(login_resp), "OK|LOGGED_IN|%d|%d\n",
                client->player.id, client->player.balance);
        send(client->player.socket, login_resp, strlen(login_resp), 0);
    } 
    else if (strcmp(msg, "LIST") == 0) {
        ev = EVENT_LIST_ROOMS;
    
        // Sestavíme zprávu pro klienta se seznamem místností
        char response[256] = "ROOMS";
        char temp[32];
        
        for (int i = 0; i < max_rooms; i++) {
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

        if (client->player.current_room != NULL) {
            on_player_leave(&client->player);
        }

        int room_id = atoi(msg + 5); // Vytáhneme číslo místnosti za JOIN|
        
        int joined = 0;
        for (int r = 0; r < max_rooms; r++) {
            if (rooms[r].id == room_id) {
                // Pojistka: sedí už v téhle místnosti?
                for (int s = 0; s < MAX_SEATS; s++) {
                    if (rooms[r].seats[s] == &client->player) {
                        joined = 1;
                        break;
                    }
                }
                if (joined) break;

                for (int s = 0; s < MAX_SEATS; s++) {
                    if (rooms[r].seats[s] == NULL) {
                        rooms[r].seats[s] = &client->player;
                        client->player.current_room = &rooms[r];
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
            register_invalid_msg(cur_idx, fds, client, "Not in a room");
            return;
        }
        
        if (place_bet(&client->player, amount)) {
            on_player_bet(client->player.current_room, &client->player, amount);
        } else {
            register_invalid_msg(cur_idx, fds, client, "Invalid bet");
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
    else if (strncmp(msg, "RECONNECT|", 10) == 0) {
        int req_id = 0;
        char req_nick[64] = {0};

        if (sscanf(msg, "RECONNECT|%d|%63s", &req_id, req_nick) != 2 || req_id <= 0) {
            const char *err = "ERR|Neplatny format RECONNECT\n";
            send(client->player.socket, err, strlen(err), 0);
            return;
        }

        // Najdeme starý odpojený slot se stejným ID (a jménem)
        int found_idx = -1;
        for (int j = 1; j < nfds; j++) {
            Player *old_p = &clients[j].player;
            if (old_p->id == req_id &&
                !old_p->is_connected &&
                strcmp(old_p->nickname, req_nick) == 0) {
                found_idx = j;
                old_p->is_connected = 1;
                old_p->disconnect_time = 0;
                break;
            }
        }

        if (found_idx == -1) {
            const char *err = "ERR|SESSION_EXPIRED\n";
            send(client->player.socket, err, strlen(err), 0);
            return;
        }

        // Přehodíme nový socket na starého hráče
        int new_fd = client->player.socket;
        int old_idx = found_idx;
        Player *old_p = &clients[old_idx].player;

        // Uvolníme dočasný nový slot (ten, pod kterým se klient právě připojil)
        // Pozor: new_fd NEZAVÍRÁME, jen ho přesuneme do starého slotu!
        fds[old_idx].fd = new_fd;
        fds[old_idx].events = POLLIN;
        old_p->socket = new_fd;
        old_p->is_connected = 1;
        old_p->disconnect_time = 0;

        // Dočasný slot označíme jako prázdný
        // (client je ukazatel na dočasný nový slot, stejně jako příslušné fds[cur_idx])
        client->player.id = 0;
        client->player.socket = -1;
        fds[cur_idx].fd = -1; // cur_idx je index vnější smyčky z main()

        // Pošleme klientovi potvrzení a jeho aktuální zůstatek
        char resp[128];
        snprintf(resp, sizeof(resp), "OK|RECONNECTED|%d|%d\n", old_p->id, old_p->balance);
        send_to_client(old_p, resp);

        // Pokud byl v místnosti, pošleme mu aktuální stůl a informujeme ostatní
        if (old_p->current_room != NULL) {
            char info_msg[192];
            snprintf(info_msg, sizeof(info_msg),
                    "INFO|Hrac %s se znovu pripojil!\n", old_p->nickname);
            for (int s = 0; s < MAX_SEATS; s++) {
                Player *other = old_p->current_room->seats[s];
                if (other != NULL && other != old_p && other->is_connected && other->socket != -1) {
                    send_to_client(other, info_msg);
                }
            }
            broadcast_table_state(old_p->current_room, 1);
        }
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
        register_invalid_msg(cur_idx, fds, client, "Neplatny prikaz");
        return;
    }

    // 2. Ověření přes náš stavový automat (tabulku přechodů)
    State next_state = allowed_transition(client->player.state, ev);

    if (next_state != STATE_NOT_ALLOWED) {
        // Přechod je platný! Změníme stav klienta.
        client->player.state = next_state;
        send(client->player.socket, "OK\n", 3, 0);
        log_event("STATE", "Hrac %s (id %d) presel do stavu: %s",
          client->player.nickname, client->player.id, state_str[client->player.state]);
    } else {
        // Neplatný stav pro tuto akci (např. poslal HIT, ale je v LOBBY)
        // Zadání vyžaduje řešení nevalidních zpráv a případné odpojení[cite: 3]
        char err_msg[128];
        snprintf(err_msg, sizeof(err_msg),
                "ERR|Nepovolena akce v tomto stavu, stav: %s\n",
                state_str[client->player.state]);
        send(client->player.socket, err_msg, strlen(err_msg), 0);
        log_event("WARN", "Nepovolena akce od %s (id %d) ve stavu %s: %s",
          client->player.nickname, client->player.id, state_str[client->player.state], msg);
    }
}

int main(int argc, char **argv) {

    int opt;
    while ((opt = getopt(argc, argv, "i:p:r:c:h")) != -1) {
        switch (opt) {
            case 'i':
                strncpy(bind_address, optarg, sizeof(bind_address) - 1);
                bind_address[sizeof(bind_address) - 1] = '\0';
                break;
            case 'p':
                bind_port = atoi(optarg);
                break;
            case 'r':
                max_rooms = atoi(optarg);
                break;
            case 'c':
                max_clients = atoi(optarg);
                break;
            case 'h':
            default:
                printf("Pouziti: %s [-i ip] [-p port] [-r mistnosti] [-c max_hracu]\n", argv[0]);
                return (opt == 'h') ? 0 : EXIT_FAILURE;
        }
    }

    if (bind_port < 1 || bind_port > 65535) {
        fprintf(stderr, "Neplatny port: %d (povoleno 1-65535)\n", bind_port);
        return EXIT_FAILURE;
    }
    if (max_rooms < 1 || max_rooms > 100) {
        fprintf(stderr, "Neplatny pocet mistnosti: %d (povoleno 1-100)\n", max_rooms);
        return EXIT_FAILURE;
    }
    if (max_clients < 2 || max_clients > 256) {
        fprintf(stderr, "Neplatny limit hracu: %d (povoleno 2-256)\n", max_clients);
        return EXIT_FAILURE;
    }

    // Dynamická alokace místností a polí pro poll()/klienty
    int fds_count = max_clients + 1; // index 0 = server socket
    rooms = calloc(max_rooms, sizeof(Room));
    struct pollfd *fds = calloc(fds_count, sizeof(struct pollfd));
    ClientConnection *clients = calloc(fds_count, sizeof(ClientConnection));
    if (!rooms || !fds || !clients) {
        perror("calloc");
        return EXIT_FAILURE;
    }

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
    addr.sin_port = htons(bind_port); // htons = host to network short (prevedeni portu do sitove endianity - big-endian)
    // inet_pton = prevedeni IP adresy z textove podoby do binarni podoby
    if (inet_pton(AF_INET, bind_address, &addr.sin_addr) <= 0) {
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

    log_event("INFO", "Server nasloucha na %s:%d (mistnosti: %d, max hracu: %d)",
          bind_address, bind_port, max_rooms, max_clients);


    for (int i = 0; i < fds_count; i++) {
        fds[i].fd = -1; // oznacime jako nepouzite
        clients[i].player.socket = -1;
        clients[i].player.state = STATE_CONNECTED;
    }

    // na zacatku mame jen server socket, ktery naslouchá na prichozí spojeni
    int nfds = 1;
    fds[0].fd = skt;
    fds[0].events = POLLIN;

    for (int i = 0; i < max_rooms; i++) {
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

        for (int i = 1; i < nfds; i++) {
            Player *p = &clients[i].player;

            // Přeskočíme prázdné / už úplně vyčištěné sloty
            if (p->id == 0) {
                continue;
            }

            // 1. KONTROLA DLOUHODOBÉHO VÝPADKU (odpojený hráč přesáhl timeout)
            if (!p->is_connected && p->disconnect_time > 0) {
                if ((current_time - p->disconnect_time) >= SHORT_DISCONNECT_TIMEOUT) {
                    log_event("TIMEOUT", "Hrac %s (id %d) dlouhodobe nedostupny -> odebiram.",
                        p->nickname, p->id);

                    Room *room = p->current_room;
                    if (room != NULL) {
                        char info_msg[192];
                        snprintf(info_msg, sizeof(info_msg),
                                "INFO|Hrac %s je dlouhodobe nedostupny a byl odebran ze hry.\n",
                                p->nickname);

                        // Upozorníme ostatní online hráče v místnosti
                        for (int s = 0; s < MAX_SEATS; s++) {
                            Player *other = room->seats[s];
                            if (other != NULL && other != p && other->is_connected && other->socket != -1) {
                                send_to_client(other, info_msg);
                            }
                        }

                        // Odebere hráče ze sedadla (a posune tah, pokud byl na řadě)
                        on_player_leave(p);

                        // Aktualizuje stůl ostatním hráčům
                        broadcast_table_state(room, 1);
                    }

                    // Úplné vyčištění slotu, aby se už nezkoušel reconnect
                    p->id = 0;
                    p->disconnect_time = 0;
                    p->turn_deadline = 0;
                    fds[i].fd = -1;
                    continue;
                }
            }

            // 2. KONTROLA ČASOVAČE NA TAH (volitelné: aby hra nevisela, když hráč nebo odpojený nic nedělá)
            if (p->current_room != NULL && p->state == STATE_MY_TURN && p->turn_deadline > 0) {
                if (current_time >= p->turn_deadline) {
                    log_event("TIMEOUT", "Hraci %s (id %d) vyprsel cas na tah -> auto STAND.",
                        p->nickname, p->id);
                    Room *room = p->current_room;
                    p->turn_deadline = 0;

                    if (p->is_connected && p->socket != -1) {
                        send_to_client(p, "INFO|Vyprsel cas na tah, automaticky STAND.\n");
                    }

                    process_player_event(p, EVENT_STAND);
                    advance_turn(room, p);
                }
            }
        }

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
                        
                        int inserted = 0;
                        for (int j = 1; j < fds_count; j++) {
                            if (fds[j].fd == -1 && clients[j].player.id == 0) {
                                memset(&clients[j], 0, sizeof(ClientConnection));

                                fds[j].fd = client_skt;
                                fds[j].events = POLLIN;
                                if (j >= nfds) {
                                    nfds = j + 1;
                                }
                                
                                clients[j].player.socket = client_skt;
                                clients[j].player.id = next_player_id++;
                                clients[j].player.is_connected = 1;
                                clients[j].player.disconnect_time = 0;
                                clients[j].player.state = STATE_CONNECTED;
                                clients[j].player.balance = 1000;
                                clients[j].rx_len = 0;

                                inserted = 1;

                                log_event("CONN", "Novy klient pripojen na indexu %d (socket %d, id %d)",
                                    j, client_skt, clients[j].player.id);
                                break;
                            }
                        }
                        if (!inserted) {
                            close(client_skt); // Plno, odmítneme
                        }
                    }
                } 
                // 2. DATA OD EXISTUJÍCÍHO KLIENTA
                else {
                    char temp_buf[64];
                    int bytes_read = recv(fds[i].fd, temp_buf, sizeof(temp_buf) - 1, 0);
                    
                    if (bytes_read <= 0) {
                        log_event("CONN", "Klient %s (id %d, socket %d) se odpojil",
                            clients[i].player.nickname[0] ? clients[i].player.nickname : "?",
                            clients[i].player.id, fds[i].fd);
                        close(fds[i].fd);
                        fds[i].fd = -1;
                        clients[i].player.socket = -1;
                        clients[i].player.is_connected = 0;
                        clients[i].player.disconnect_time = time(NULL);

                        Room *room = clients[i].player.current_room;
                        if (room != NULL) {
                            char info_msg[192];
                            snprintf(info_msg, sizeof(info_msg),
                                    "INFO|Hrac %s se odpojil (ceka se na navrat)\n",
                                    clients[i].player.nickname);

                            // Použij jinou proměnnou než i, např. s
                            for (int s = 0; s < MAX_SEATS; s++) {
                                Player *p = room->seats[s];
                                if (p != NULL && p->is_connected && p->socket != -1) {
                                    send_to_client(p, info_msg);
                                }
                            }

                            // Aktualizuj i TABLE|, aby ostatní viděli aktuální stav
                            broadcast_table_state(room, 1);
                        }
                    } 
                    else {
                        // Kontrola přetečení bufferu
                        if (clients[i].rx_len + bytes_read < BUFFER_SIZE - 1) {
                            memcpy(clients[i].rx_buffer + clients[i].rx_len, temp_buf, bytes_read);
                            clients[i].rx_len += bytes_read;
                            clients[i].rx_buffer[clients[i].rx_len] = '\0';
                        } else {
                            // Buffer přetekl - odpojíme POUZE tohoto klienta, server neukončujeme!
                            log_event("WARN", "Klient (id %d, socket %d): Preteceni bufferu -> odpojuji.",
                                clients[i].player.id, fds[i].fd);
                            const char *err = "ERR|Message too long, disconnecting.\n";
                            send(fds[i].fd, err, strlen(err), 0);

                            if (clients[i].player.current_room != NULL) {
                                on_player_leave(&clients[i].player);
                                broadcast_table_state(clients[i].player.current_room, 1);
                            }

                            close(fds[i].fd);
                            fds[i].fd = -1;
                            clients[i].player.socket = -1;
                            clients[i].player.is_connected = 0;
                            clients[i].player.id = 0;
                            clients[i].player.current_room = NULL;
                            clients[i].rx_len = 0;
                            continue;
                        }

                        char *newline_pos;
                        while ((newline_pos = strchr(clients[i].rx_buffer, '\n')) != NULL) {
                            *newline_pos = '\0';
                            
                            process_client_message(i, fds, clients, nfds, clients[i].rx_buffer);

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
    free(rooms);
    free(fds);
    free(clients);
    return 0;
}
