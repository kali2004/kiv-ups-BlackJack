import pygame
import server
import math
import logging

logging.basicConfig(
    filename="client.log",
    level=logging.INFO,
    format="%(asctime)s [%(levelname)s] %(message)s",
    encoding="utf-8",
)

SERVER_IP = "127.0.0.1"
SERVER_PORT = 10000  # Změň podle svého portu v C serveru

def draw_card(screen, rank_font, suit_font, rect, card_str):
    # Rub zakryté karty dealera ("?")
    if card_str == "?":
        pygame.draw.rect(screen, (30, 60, 150), rect, border_radius=8)
        pygame.draw.rect(screen, (255, 255, 255), rect, 2, border_radius=8)
        return

    # Bílý podklad karty + rámeček
    pygame.draw.rect(screen, (250, 250, 250), rect, border_radius=8)
    pygame.draw.rect(screen, (30, 30, 30), rect, 2, border_radius=8)

    rank = card_str[:-1]  # "2".."10", "J", "Q", "K", "A"
    suit = card_str[-1]   # "H", "D", "C", "S"

    suit_map = {
        "H": ("♥", (210, 30, 30)),   # Červená srdce
        "D": ("♦", (210, 30, 30)),   # Červené káry
        "C": ("♣", (20, 20, 20)),    # Černé kříže
        "S": ("♠", (20, 20, 20)),    # Černé piky
    }
    symbol, color = suit_map.get(suit, ("?", (0, 0, 0)))

    # Hodnota v levém horním rohu
    rank_surf = rank_font.render(rank, True, color)
    screen.blit(rank_surf, (rect.x + 7, rect.y + 5))

    # Velký znak uprostřed karty
    sym_surf = suit_font.render(symbol, True, color)
    screen.blit(sym_surf, sym_surf.get_rect(center=(rect.centerx, rect.centery + 8)))

def calculate_hand_value(cards: list[str]) -> int:
    total = 0
    aces = 0

    for card in cards:
        if not card or card == "?":
            # Skip hidden dealer hole card or empty entries
            continue

        rank = card[:-1]  # Everything except the last suit letter ("2".."10", "J", "Q", "K", "A")

        if rank in ("J", "Q", "K"):
            total += 10
        elif rank == "A":
            total += 11
            aces += 1
        else:
            total += int(rank)

    # Convert Aces from 11 to 1 if the hand would otherwise bust
    while total > 21 and aces > 0:
        total -= 10
        aces -= 1

    return total

def parse_table_state(msg: str, my_id: int):
    dealer_cards = []
    seats = []

    parts = msg.split("|")[1:]
    for part in parts:
        if part.startswith("DEALER:"):
            raw_dealer = part.split(":", 1)[1].strip()
            if raw_dealer and raw_dealer != "-":
                cards_only = raw_dealer.split(" ")[0]
                dealer_cards = [c for c in cards_only.split(",") if c]

        elif part.startswith("SEAT"):
            fields = part.split(":", 6)
            if len(fields) < 7:
                continue

            seat_tag, id_str, name, raw_cards, total_str, bet_str, state = fields
            player_id = int(id_str) if id_str.isdigit() else -1

            if raw_cards == "-" or not raw_cards.strip():
                cards = []
            else:
                cards_only = raw_cards.split(" ")[0]
                cards = [c for c in cards_only.split(",") if c]

            is_offline = state.endswith("_OFFLINE")
            if is_offline:
                state = state[:-8]

            seats.append({
                "seat": seat_tag,
                "id": player_id,
                "name": name,
                "cards": cards,
                "total": int(total_str) if total_str.isdigit() else 0,
                "bet": int(bet_str) if bet_str.isdigit() else 0,
                "state": state,
                "is_offline": is_offline,
                "is_me": (my_id > 0 and player_id == my_id),
            })

    return dealer_cards, seats

def draw_button(screen, font, rect, text, bg_color=(40, 120, 200), text_color=(255, 255, 255)):
    pygame.draw.rect(screen, bg_color, rect, border_radius=8)
    pygame.draw.rect(screen, (255, 255, 255), rect, 2, border_radius=8)
    surf = font.render(text, True, text_color)
    screen.blit(surf, surf.get_rect(center=rect.center))

SUIT_MAP = {
    "H": ("♥", (210, 30, 30)),
    "D": ("♦", (210, 30, 30)),
    "C": ("♣", (20, 20, 20)),
    "S": ("♠", (20, 20, 20)),
}
def draw_result_overlay(screen, big_font, sub_font, result):
    w, h = screen.get_size()

    # Tmavý poloprůhledný podklad přes celou obrazovku
    dim = pygame.Surface((w, h), pygame.SRCALPHA)
    dim.fill((0, 0, 0, 155))
    screen.blit(dim, (0, 0))

    # Středový rámeček
    box = pygame.Rect(0, 0, min(560, w - 80), 230)
    box.center = (w // 2, h // 2)
    pygame.draw.rect(screen, (20, 42, 30), box, border_radius=20)
    pygame.draw.rect(screen, result["color"], box, 4, border_radius=20)

    # Velký nápis (VÝHRA / PROHRA / REMÍZA)
    title_surf = big_font.render(result["title"], True, result["color"])
    screen.blit(title_surf, title_surf.get_rect(center=(box.centerx, box.centery - 38)))

    # Částka
    amt_surf = sub_font.render(result["amount"], True, (255, 255, 255))
    screen.blit(amt_surf, amt_surf.get_rect(center=(box.centerx, box.centery + 26)))

    # Malá nápověda na zavření
    hint_surf = sub_font.render("Klikni kamkoliv pro pokračování", True, (190, 200, 195))
    # (případně použij menší debug_font, ať to nepřebíjí částku)
    screen.blit(hint_surf, hint_surf.get_rect(center=(box.centerx, box.bottom - 28)))

def draw_table_background(screen):
    w, h = screen.get_size()
    screen.fill((14, 48, 28))  # Tmavší okolí mimo stůl

    # Zakulacený okraj stolu (dřevěný lem + zelené plátno + jemná zlatá linka)
    table_rect = pygame.Rect(int(w * 0.02), -int(h * 0.32), int(w * 0.96), int(h * 1.15))
    pygame.draw.ellipse(screen, (72, 42, 22), table_rect)
    pygame.draw.ellipse(screen, (22, 108, 52), table_rect.inflate(-24, -24))
    pygame.draw.ellipse(screen, (205, 175, 95), table_rect.inflate(-60, -60), 2)

def make_card_surface(rank_font, suit_font, w, h, card_str, radius=10):
    surf = pygame.Surface((w, h), pygame.SRCALPHA)

    # Jemný stín uvnitř/pod kartou řešíme při blitu; tady jen samotná karta
    if card_str == "?":
        pygame.draw.rect(surf, (32, 66, 155), (0, 0, w, h), border_radius=radius)
        pygame.draw.rect(surf, (255, 255, 255), (0, 0, w, h), 2, border_radius=radius)
        pygame.draw.rect(surf, (130, 165, 235), (6, 6, w - 12, h - 12), 1, border_radius=max(4, radius - 3))
        return surf

    pygame.draw.rect(surf, (250, 250, 248), (0, 0, w, h), border_radius=radius)
    pygame.draw.rect(surf, (35, 35, 35), (0, 0, w, h), 2, border_radius=radius)

    rank = card_str[:-1]
    suit = card_str[-1]
    symbol, color = SUIT_MAP.get(suit, ("?", (0, 0, 0)))

    r_surf = rank_font.render(rank, True, color)
    surf.blit(r_surf, (max(4, w // 10), max(3, h // 18)))

    s_surf = suit_font.render(symbol, True, color)
    surf.blit(s_surf, s_surf.get_rect(center=(w // 2, int(h * 0.57))))
    return surf

def draw_hand_fan(screen, cards, center_x, center_y, card_w, card_h,
                  rank_font, suit_font, spacing, fan_deg=5.0, curve_px=2.5, radius=10):
    if not cards:
        return

    n = len(cards)
    mid = (n - 1) / 2.0

    for idx, card in enumerate(cards):
        offset = idx - mid
        cx = center_x + offset * spacing
        cy = center_y + (offset ** 2) * curve_px
        angle = -offset * fan_deg  # Kladný úhel v Pygame točí proti směru hodin

        base = make_card_surface(rank_font, suit_font, card_w, card_h, card, radius=radius)
        # Lehký stín
        shadow = pygame.Surface((card_w, card_h), pygame.SRCALPHA)
        pygame.draw.rect(shadow, (0, 0, 0, 65), (0, 0, card_w, card_h), border_radius=radius)

        rot_shadow = pygame.transform.rotozoom(shadow, angle, 1.0)
        rot_card = pygame.transform.rotozoom(base, angle, 1.0)

        screen.blit(rot_shadow, rot_shadow.get_rect(center=(cx + 3, cy + 4)))
        screen.blit(rot_card, rot_card.get_rect(center=(cx, cy)))

# --- Ukázka napojení do Pygame smyčky ---
def main():
    pygame.init()
    screen = pygame.display.set_mode((900, 650))
    pygame.display.set_caption("Blackjack UPS")
    font = pygame.font.SysFont("arial", 24)
    debug_font = pygame.font.SysFont("arial", 24)

    # Malé karty (ostatní hráči + případně dealer)
    small_rank_font = pygame.font.SysFont("arial", 15, bold=True)
    small_suit_font = pygame.font.SysFont("segoeuisymbol,dejavusans", 24)

    banner_big_font = pygame.font.SysFont("arial", 64, bold=True)
    banner_sub_font = pygame.font.SysFont("arial", 28, bold=True)
    result_overlay = None

    # Velké karty (tvoje ruka)
    big_rank_font = pygame.font.SysFont("arial", 24, bold=True)
    big_suit_font = pygame.font.SysFont("segoeuisymbol,dejavusans", 42)

    big_font = pygame.font.SysFont("arial", 36, bold=True)
    clock = pygame.time.Clock()
    card_rank_font = pygame.font.SysFont("arial", 22, bold=True)
    card_suit_font = pygame.font.SysFont("segoeuisymbol,dejavusans", 42)

    net = server.NetworkClient(SERVER_IP, SERVER_PORT)

    # --- STAV KLIENTA ---
    current_screen = "LOGIN"  # "LOGIN", "LOBBY", "TABLE"
    nickname = ""
    rooms_list = []           # Např. [("1", "Mistnost1:0/8"), ...]
    status_text = "Zadej přezdívku a připoj se"

    # Stav hry v klientovi (podle toho bude Pygame kreslit)
    my_id = 0
    dealer_cards = []
    table_seats = []
    balance = 1000
    can_bet = True
    is_my_turn = False

    # UI prvky (obdélníky pro klikání)
    refresh_btn = pygame.Rect(650, 50, 180, 40)

    current_bet = 100

    bet_minus_1000 = pygame.Rect(60, 550, 90, 50)
    bet_minus_100  = pygame.Rect(160, 550, 90, 50)
    bet_plus_100   = pygame.Rect(260, 550, 90, 50)
    bet_plus_1000  = pygame.Rect(360, 550, 90, 50)
    bet_send_btn   = pygame.Rect(470, 550, 180, 50)

    hit_btn = pygame.Rect(250, 550, 160, 50)
    stand_btn = pygame.Rect(450, 550, 160, 50)
    double_btn = pygame.Rect(650, 550, 160, 50)
    surr_btn = pygame.Rect(50, 550, 160, 50)

    leave_btn = pygame.Rect(700, 20, 170, 40)

    # přestávka pro dealera 
    dealer_visible_count = 0   # Kolik karet dealera se právě ukazuje
    dealer_reveal_timer = 0    # Čas (v ms), kdy se odhalila poslední karta
    DEALER_REVEAL_DELAY = 500  # 0.5 sekundy

    # opožděný zůstatek s opožděním dealera
    pending_balance = None
    pending_result_text = ""

    # pomocné proměné na časování připojení kola a odpojení
    reconnecting = False
    reconnect_timer = 0
    reconnect_start_time = 0
    RECONNECT_INTERVAL = 2000   # Zkouší každé 2 sekundy
    RECONNECT_MAX_TIME = 30000  # Po 30 s přestane (dlouhodobý výpadek)

    ip_text = SERVER_IP          # Předvyplněno "127.0.0.1"
    port_text = str(SERVER_PORT) # Předvyplněno "10000"
    active_input = "NICK"        # "NICK", "IP", "PORT"

    input_rect = pygame.Rect(300, 210, 300, 42)
    ip_rect    = pygame.Rect(300, 275, 200, 42)
    port_rect  = pygame.Rect(515, 275, 85, 42)
    login_btn  = pygame.Rect(350, 345, 200, 45)

    def try_connect_and_login():
        nonlocal net, status_text
        host = ip_text.strip()
        if not host or not nickname.strip():
            status_text = "Vyplň přezdívku i IP adresu."
            return
        if not port_text.isdigit() or not (1 <= int(port_text) <= 65535):
            status_text = "Port musí být číslo 1–65535."
            return

        net = server.NetworkClient(host, int(port_text))
        if not net.connect():
            status_text = f"Server {host}:{port_text} je nedostupný."
            logging.error("Server %s:%s je nedostupny", host, port_text)
            return

        logging.info("Pripojeno k serveru %s:%s jako %s", host, port_text, nickname.strip())
        net.send_command(f"LOGIN|{nickname.strip()}")
        net.send_command("LIST")

    invalid_server_msgs = 0
    MAX_INVALID_SERVER_MSGS = 3

    running = True
    while running:
        # 1. ZPRACOVÁNÍ ZPRÁV ZE SERVERU
        while not net.msg_queue.empty():
            msg = net.msg_queue.get()

            logging.info("SERVER: %s", msg)

            if msg.startswith("ROOMS|"):
                # Např. "ROOMS|Mistnost1:0/8|Mistnost2:1/8"
                current_screen = "LOBBY"
                rooms_list.clear()
                parts = msg.split("|")[1:]
                for idx, item in enumerate(parts, start=1):
                    rooms_list.append((str(idx), item))
                status_text = "Vyber stůl"
            elif msg.startswith("OK|LOGGED_IN|"):
                parts = msg.split("|")
                my_id = int(parts[2])
                if len(parts) >= 4:
                    balance = int(parts[3])
                current_bet = min(100, balance) if balance > 0 else 0
                with open("session.txt", "w") as f:
                    f.write(f"{my_id}|{nickname}")

            elif msg.startswith("OK|RECONNECTED|"):
                parts = msg.split("|")
                my_id = int(parts[2])
                balance = int(parts[3])
                reconnecting = False
                status_text = "Znovu připojeno!"
                current_screen = "TABLE"

            elif msg.startswith("OK|JOINED"):
                current_screen = "TABLE"
                player_cards = []
                dealer_cards = []
                can_bet = True
                is_my_turn = False
                status_text = "Vsaď žetony pro začátek kola"

            elif msg.startswith("ERR|SESSION_EXPIRED"):
                reconnecting = False
                current_screen = "LOGIN"
                status_text = "Spojení vypršelo (dlouhodobý výpadek). Přihlas se znovu."

            elif msg.startswith("OK|BET_ACCEPTED"):
                can_bet = False
                status_text = "Sázka přijata, čekám na ostatní hráče..."

            elif msg.startswith("DEAL|") or msg.startswith("HIT_OK|"):
                # "DEAL|YOUR_CARDS:10C,QS (20)|DEALER:4S,?"
                parts = msg.split("|")
                can_bet = False
                p_raw = parts[1].split(":")[1]  # "10C,QS (20)"
                d_raw = parts[2].split(":")[1]  # "4S,?"
                player_cards = p_raw.split(" ")[0].split(",")
                dealer_cards = d_raw.split(" ")[0].split(",")
                status_text = f"Tvoje ruka: {p_raw}"

            elif msg.startswith("YOUR_TURN"):
                is_my_turn = True
                can_bet = False
                status_text = "JSI NA TAHU! Zvol HIT nebo STAND"
                pygame.display.flip()

            elif msg.startswith("BUST|"):
                is_my_turn = False
                can_bet = True
                parts = msg.split("|")
                player_cards = parts[1].split(":")[1].split(" ")[0].split(",")
                status_text = "BUST! Přetáhl jsi 21."

            elif msg.startswith("ROUND_END|"):
                is_my_turn = False
                can_bet = True
                parts = msg.split("|")
                # parts[2] = "DEALER_FULL:4S,4C,2D,8S (18)", parts[3] = "BALANCE:1100"
                d_raw = parts[2].split(":")[1]
                dealer_cards = d_raw.split(" ")[0].split(",")
                pending_balance = int(parts[3].split(":")[1])
                status_text = f"Konec kola! Dealer: {d_raw} | Vsaď znovu"

                # Pokud se dealer nemá co odkrývat (všechny karty už jsou vidět), připiš to hned:
                if dealer_visible_count >= len(dealer_cards):
                    balance = pending_balance
                    pending_balance = None
            elif msg.startswith("HIT_21|"):
                is_my_turn = False
                can_bet = False
                status_text = "Máš 21! Čekáš na ostatní..."

            elif msg.startswith("TABLE|"):
                new_dealer_cards, new_seats = parse_table_state(msg, my_id)

                # Kontrola, jestli v nové zprávě vůbec nějaké karty jsou
                dealer_has_cards = len(new_dealer_cards) > 0
                any_player_has_cards = any(len(s["cards"]) > 0 for s in new_seats)

                my_seat = next((s for s in new_seats if s["is_me"]), None)
                if my_seat is not None:
                    can_bet = (my_seat["state"] == "BETTING")
                    is_my_turn = (my_seat["state"] == "MY_TURN")
                    
                if dealer_has_cards or any_player_has_cards:
                    # Běží hra nebo právě přišel finální stav s odkrytým dealerem -> aktualizujeme vše
                    if "?" in new_dealer_cards or len(new_dealer_cards) <= 2:
                        dealer_cards = new_dealer_cards
                        dealer_visible_count = len(dealer_cards)
                        dealer_reveal_timer = pygame.time.get_ticks()
                    else:
                        if new_dealer_cards != dealer_cards:
                            dealer_cards = new_dealer_cards
                            dealer_visible_count = min(dealer_visible_count, len(dealer_cards))
                            if dealer_visible_count == 0:
                                dealer_visible_count = 1
                            dealer_reveal_timer = pygame.time.get_ticks()

                    table_seats = new_seats
                else:
                    # Přišla zpráva po vynulování (všichni jsou v BETTING a mají '-')
                    # -> karty na plátně NECHÁME ležet, jen aktualizujeme sázky a stavy tlačítek!
                    for new_s in new_seats:
                        old_s = next((s for s in table_seats if s["id"] == new_s["id"]), None)
                        if old_s:
                            old_s["bet"] = new_s["bet"]
                            old_s["state"] = new_s["state"]
                            old_s["name"] = new_s["name"]
                        else:
                            table_seats.append(new_s)

                    # Odstraníme hráče, kteří mezitím odešli
                    active_ids = {s["id"] for s in new_seats}
                    table_seats = [s for s in table_seats if s["id"] in active_ids]

            elif msg.startswith("ERR|"):
                status_text = "Chyba: " + msg[4:]
                if "disconnecting" in msg.lower():
                    my_id = 0
                    reconnecting = False
                    current_screen = "LOGIN"
            elif msg.startswith("INFO|"):
                status_text = msg[5:]

            elif msg == "DISCONNECTED":
                pass
            elif msg == "OK" or msg.startswith("OK|"):
                pass
            else:
                invalid_server_msgs += 1
                logging.warning("Nevalidni zprava (%d/%d): %r", invalid_server_msgs, MAX_INVALID_SERVER_MSGS, msg)
                if invalid_server_msgs >= MAX_INVALID_SERVER_MSGS:
                    invalid_server_msgs = 0
                    my_id = 0
                    reconnecting = False
                    net.disconnect()
                    current_screen = "LOGIN"
                    status_text = "Server posílá nevalidní data – odpojeno."


        # 2. ZPRACOVÁNÍ VSTUPŮ UŽIVATELE (MYŠ + KLÁVESNICE)
        for event in pygame.event.get():
            if event.type == pygame.QUIT:
                running = False
            elif event.type == pygame.KEYDOWN and event.key == pygame.K_d and current_screen != "LOGIN":
                net.disconnect()

            elif current_screen == "LOGIN":
                if event.type == pygame.MOUSEBUTTONDOWN and event.button == 1:
                    if input_rect.collidepoint(event.pos):
                        active_input = "NICK"
                    elif ip_rect.collidepoint(event.pos):
                        active_input = "IP"
                    elif port_rect.collidepoint(event.pos):
                        active_input = "PORT"
                    elif login_btn.collidepoint(event.pos):
                        try_connect_and_login()

                elif event.type == pygame.KEYDOWN:
                    if event.key == pygame.K_RETURN:
                        try_connect_and_login()
                    elif event.key == pygame.K_TAB:
                        order = ["NICK", "IP", "PORT"]
                        active_input = order[(order.index(active_input) + 1) % 3]
                    elif event.key == pygame.K_BACKSPACE:
                        if active_input == "NICK":
                            nickname = nickname[:-1]
                        elif active_input == "IP":
                            ip_text = ip_text[:-1]
                        elif active_input == "PORT":
                            port_text = port_text[:-1]
                    elif event.unicode.isprintable():
                        if active_input == "NICK" and len(nickname) < 20:
                            nickname += event.unicode
                        elif active_input == "IP" and len(ip_text) < 40:
                            ip_text += event.unicode
                        elif active_input == "PORT" and event.unicode.isdigit() and len(port_text) < 5:
                            port_text += event.unicode

            elif current_screen == "LOBBY":
                if event.type == pygame.MOUSEBUTTONDOWN and event.button == 1:
                    if refresh_btn.collidepoint(event.pos):
                        net.send_command("LIST")
                    # Kontrola kliknutí na jednotlivé místnosti
                    for i, (room_id, _) in enumerate(rooms_list):
                        r_rect = pygame.Rect(250, 150 + i * 70, 400, 50)
                        if r_rect.collidepoint(event.pos):
                            net.send_command(f"JOIN|{room_id}")

            elif current_screen == "TABLE":
                if event.type == pygame.MOUSEBUTTONDOWN and event.button == 1:
                    if leave_btn.collidepoint(event.pos):
                        net.send_command("LEAVE")
                        net.send_command("LIST")
                    if result_overlay is not None:
                        result_overlay = None
                        continue
                    elif is_my_turn and hit_btn.collidepoint(event.pos):
                        net.send_command("HIT")
                    elif is_my_turn and stand_btn.collidepoint(event.pos):
                        is_my_turn = False
                        net.send_command("STAND")
                    elif is_my_turn and double_btn.collidepoint(event.pos):
                        is_my_turn = False
                        net.send_command("DOUBLE")
                    elif is_my_turn and surr_btn.collidepoint(event.pos):
                        is_my_turn = False
                        net.send_command("SURRENDER")
                    elif can_bet:
                        if bet_minus_1000.collidepoint(event.pos):
                            current_bet = max(0, current_bet - 1000)
                        elif bet_minus_100.collidepoint(event.pos):
                            current_bet = max(0, current_bet - 100)
                        elif bet_plus_100.collidepoint(event.pos):
                            current_bet = min(balance, current_bet + 100)
                        elif bet_plus_1000.collidepoint(event.pos):
                            current_bet = min(balance, current_bet + 1000)
                        elif bet_send_btn.collidepoint(event.pos) and current_bet > 0:
                            if current_bet > balance:
                                current_bet = balance
                            else:
                                net.send_command(f"BET|{current_bet}")

        # 3. VYKRESLENÍ AKTUÁLNÍ OBRAZOVKY
        screen.fill((20, 90, 45))

        now = pygame.time.get_ticks()
        
        if not net.connected and my_id > 0 and current_screen != "LOGIN":
            if not reconnecting:
                reconnecting = True
                reconnect_start_time = now
                reconnect_timer = now
                status_text = "Spojení přerušeno, zkouším se znovu připojit..."
                logging.warning("Spojeni preruseno (id=%s), startuji auto-reconnect", my_id)

            # Pokud už uběhlo víc než 30 s -> dlouhodobý výpadek, stop auto-reconnect
            if now - reconnect_start_time >= RECONNECT_MAX_TIME:
                reconnecting = False
                current_screen = "LOGIN"
                status_text = "Dlouhodobý výpadek spojení. Připoj se prosím znovu ručně."
                logging.error("Dlouhodoby vypadek spojeni (id=%s), auto-reconnect ukoncen", my_id)
            elif now - reconnect_timer >= RECONNECT_INTERVAL:
                reconnect_timer = now
                logging.info("Pokus o reconnect pro id=%s (%s)", my_id, nickname)
                if net.connect():  # Tvoje metoda na vytvoření nového socketu a spuštění vlákna
                    net.send_command(f"RECONNECT|{my_id}|{nickname}\n")

        if current_screen == "LOGIN":
            title = big_font.render("BLACKJACK - PŘIHLÁŠENÍ", True, (255, 255, 255))
            screen.blit(title, title.get_rect(center=(450, 140)))

            for rect, text, key, lbl in [
                (input_rect, nickname, "NICK", "Přezdívka:"),
                (ip_rect, ip_text, "IP", "IP:"),
                (port_rect, port_text, "PORT", "Port:"),
            ]:
                pygame.draw.rect(screen, (255, 255, 255), rect, border_radius=5)
                border = (255, 220, 60) if active_input == key else (120, 120, 120)
                pygame.draw.rect(screen, border, rect, 3, border_radius=5)
                lbl_surf = font.render(lbl, True, (220, 235, 225))
                screen.blit(lbl_surf, (rect.x, rect.y - 24))
                txt_surf = font.render(text, True, (0, 0, 0))
                screen.blit(txt_surf, (rect.x + 10, rect.y + 8))
            draw_button(screen, font, login_btn, "Připojit")

        elif current_screen == "LOBBY":
            bal_surf = font.render(f"Zůstatek: {balance} $", True, (255, 220, 80))
            screen.blit(bal_surf, (30, 25))
            title = big_font.render(f"LOBBY (Hráč: {nickname})", True, (255, 255, 255))
            screen.blit(title, (50, 50))
            draw_button(screen, font, refresh_btn, "Obnovit")
            for i, (room_id, label) in enumerate(rooms_list):
                r_rect = pygame.Rect(250, 150 + i * 70, 400, 50)
                draw_button(screen, font, r_rect, f"Připojit: {label}", (30, 140, 80))

        elif current_screen == "TABLE":
            draw_button(screen, font, leave_btn, "Opustit stůl", (180, 50, 50))
            bal_surf = font.render(f"Zůstatek: {balance} $", True, (255, 220, 80))
            screen.blit(bal_surf, (30, 25))
                        
            if dealer_visible_count < len(dealer_cards):
                if now - dealer_reveal_timer >= DEALER_REVEAL_DELAY:
                    dealer_visible_count += 1
                    dealer_reveal_timer = now

            # Jakmile jsou všechny karty dealera odkryté, připíšeme čekající zůstatek
            if pending_balance is not None and dealer_visible_count >= len(dealer_cards):
                diff = pending_balance - balance
                balance = pending_balance      
                pending_balance = None
                if pending_result_text:
                    status_text = pending_result_text
                    pending_result_text = ""

                if diff > 0:
                    result_overlay = {
                        "title": "VÝHRA!",
                        "amount": f"+{diff} $",
                        "color": (80, 235, 110),
                    }
                elif diff < 0:
                    result_overlay = {
                        "title": "PROHRA",
                        "amount": f"{diff} $",
                        "color": (240, 80, 80),
                    }
                else:
                    result_overlay = {
                        "title": "REMÍZA",
                        "amount": "0 $",
                        "color": (255, 215, 70),
                    }        

            shown_dealer_cards = dealer_cards[:dealer_visible_count]

            draw_table_background(screen)
            w, h = screen.get_size()

            draw_button(screen, font, leave_btn, "Opustit stůl", (180, 50, 50))
            bal_surf = font.render(f"Zůstatek: {balance} $", True, (255, 220, 80))
            screen.blit(bal_surf, (30, 25))

            # 1. DEALER (nahoře uprostřed)
            dealer_total = calculate_hand_value(shown_dealer_cards)
            d_lbl = font.render(f"Dealer: {dealer_total}", True, (255, 255, 255))
            screen.blit(d_lbl, d_lbl.get_rect(center=(w // 2, 62)))

            draw_hand_fan(
                screen, shown_dealer_cards,
                center_x=w // 2, center_y=122,
                card_w=64, card_h=92,
                rank_font=small_rank_font, suit_font=small_suit_font,
                spacing=72, fan_deg=0, curve_px=0, radius=9
            )

            # Rozdělení na moje sedadlo a ostatní hráče
            my_seat = next((s for s in table_seats if s["is_me"]), None)
            other_seats = [s for s in table_seats if not s["is_me"]]

            # 2. OSTATNÍ HRÁČI (rozmístění do oblouku podle počtu)
            arc_angles_map = {
                1: [0.50],
                2: [0.76, 0.24],
                3: [0.85, 0.50, 0.15],
                4: [0.88, 0.63, 0.37, 0.12],
            }
            n_others = len(other_seats)
            if n_others > 0:
                norm_angles = arc_angles_map.get(
                    n_others,
                    [0.88 - i * (0.76 / max(n_others - 1, 1)) for i in range(n_others)]
                )
                arc_cx = w * 0.5
                arc_cy = h * 0.30
                arc_rx = w * 0.39
                arc_ry = h * 0.16

                for seat, norm_a in zip(other_seats, norm_angles):
                    rad = norm_a * math.pi
                    sx = int(arc_cx + math.cos(rad) * arc_rx)
                    sy = int(arc_cy + math.sin(rad) * arc_ry)

                    color = (255, 220, 60) if seat["state"] == "MY_TURN" else (255, 255, 255)
                    if seat.get("is_offline", False):
                        color = (240, 80, 80)  # Červená pro odpojeného hráče
                        label_text = f"{seat['name']} (odpojen) | {seat['bet']}$"
                    else:
                        color = (255, 220, 60) if seat["state"] == "MY_TURN" else (255, 255, 255)
                        label_text = f"{seat['name']} ({seat['total']}) | {seat['bet']}$"

                    name_surf = debug_font.render(label_text, True, color)
                    screen.blit(name_surf, name_surf.get_rect(center=(sx, sy - 46)))

                    if seat["cards"]:
                        draw_hand_fan(
                            screen, seat["cards"],
                            center_x=sx, center_y=sy,
                            card_w=48, card_h=70,
                            rank_font=small_rank_font, suit_font=small_suit_font,
                            spacing=20, fan_deg=5.5, curve_px=2.5, radius=7
                        )
                    else:
                        slot = pygame.Rect(0, 0, 48, 70)
                        slot.center = (sx, sy)
                        pygame.draw.rect(screen, (200, 220, 200), slot, 1, border_radius=7)

            # 3. TVOJE RUKA (dole uprostřed, větší a výraznější)
            if my_seat:
                my_color = (255, 220, 60) if my_seat["state"] == "MY_TURN" else (130, 255, 150)
                my_lbl = font.render(
                    f"TY: {my_seat['name']} ({my_seat['total']})  |  Sázka: {my_seat['bet']} $",
                    True, my_color
                )
                screen.blit(my_lbl, my_lbl.get_rect(center=(w // 2, int(h * 0.62))))

                if my_seat["cards"]:
                    draw_hand_fan(
                        screen, my_seat["cards"],
                        center_x=w // 2, center_y=int(h * 0.74),
                        card_w=82, card_h=118,
                        rank_font=big_rank_font, suit_font=big_suit_font,
                        spacing=54, fan_deg=4.0, curve_px=3.0, radius=12
                    )

            # Akční tlačítka podle fáze hry
            if can_bet:
                draw_button(screen, font, bet_minus_1000, "-1000", (150, 60, 60))
                draw_button(screen, font, bet_minus_100,  "-100",  (180, 80, 60))
                draw_button(screen, font, bet_plus_100,   "+100",  (60, 140, 80))
                draw_button(screen, font, bet_plus_1000,  "+1000", (40, 120, 60))
                draw_button(screen, font, bet_send_btn, f"Vsadit {current_bet}", (200, 150, 30))
            elif is_my_turn:
                draw_button(screen, font, hit_btn, "HIT", (40, 150, 60))
                draw_button(screen, font, stand_btn, "STAND", (180, 60, 60))
                draw_button(screen, font, double_btn, "DOUBLE", (180, 180, 60))
                draw_button(screen, font, surr_btn, "SURRENDER", (180, 180, 180))

        # Stavový řádek dole na každé obrazovce
        st_surf = font.render(status_text, True, (230, 230, 230))
        screen.blit(st_surf, (30, 610))

        if current_screen == "TABLE" and result_overlay is not None:
            draw_result_overlay(screen, banner_big_font, banner_sub_font, result_overlay)

        pygame.display.flip()
        clock.tick(60)

    pygame.quit()

if __name__ == "__main__":
    main()