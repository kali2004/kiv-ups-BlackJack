import pygame
import server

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

def draw_button(screen, font, rect, text, bg_color=(40, 120, 200), text_color=(255, 255, 255)):
    pygame.draw.rect(screen, bg_color, rect, border_radius=8)
    pygame.draw.rect(screen, (255, 255, 255), rect, 2, border_radius=8)
    surf = font.render(text, True, text_color)
    screen.blit(surf, surf.get_rect(center=rect.center))

# --- Ukázka napojení do Pygame smyčky ---
def main():
    pygame.init()
    screen = pygame.display.set_mode((900, 650))
    pygame.display.set_caption("Blackjack UPS")
    font = pygame.font.SysFont("arial", 24)
    big_font = pygame.font.SysFont("arial", 36, bold=True)
    clock = pygame.time.Clock()
    card_rank_font = pygame.font.SysFont("arial", 22, bold=True)
    card_suit_font = pygame.font.SysFont("segoeuisymbol,dejavusans", 42)

    net = server.NetworkClient(SERVER_IP, SERVER_PORT)
    net.connect()

    # --- STAV KLIENTA ---
    current_screen = "LOGIN"  # "LOGIN", "LOBBY", "TABLE"
    nickname = ""
    rooms_list = []           # Např. [("1", "Mistnost1:0/8"), ...]
    status_text = "Zadej přezdívku a připoj se"

    # Stav hry v klientovi (podle toho bude Pygame kreslit)
    player_cards = []
    dealer_cards = []
    balance = 1000
    can_bet = True
    is_my_turn = False

    # UI prvky (obdélníky pro klikání)
    input_rect = pygame.Rect(300, 250, 300, 45)
    login_btn = pygame.Rect(350, 320, 200, 45)
    refresh_btn = pygame.Rect(650, 50, 180, 40)

    bet100_btn = pygame.Rect(250, 550, 160, 50)
    bet1000_btn = pygame.Rect(480, 550, 160, 50)
    hit_btn = pygame.Rect(250, 550, 160, 50)
    stand_btn = pygame.Rect(450, 550, 160, 50)
    leave_btn = pygame.Rect(700, 20, 170, 40)

    running = True
    while running:
        # 1. ZPRACOVÁNÍ ZPRÁV ZE SERVERU
        while not net.msg_queue.empty():
            msg = net.msg_queue.get()
            print("SERVER:", msg)

            if msg.startswith("ROOMS|"):
                # Např. "ROOMS|Mistnost1:0/8|Mistnost2:1/8"
                current_screen = "LOBBY"
                rooms_list.clear()
                parts = msg.split("|")[1:]
                for idx, item in enumerate(parts, start=1):
                    rooms_list.append((str(idx), item))
                status_text = "Vyber stůl"

            elif msg.startswith("OK|JOINED"):
                current_screen = "TABLE"
                player_cards = []
                dealer_cards = []
                can_bet = True
                is_my_turn = False
                status_text = "Vsaď žetony pro začátek kola"

            elif msg.startswith("OK|BET_ACCEPTED"):
                can_bet = False
                status_text = "Sázka přijata, čekám na ostatní hráče..."

            elif msg.startswith("DEAL|") or msg.startswith("HIT_OK|"):
                # "DEAL|YOUR_CARDS:10C,QS (20)|DEALER:4S,?"
                parts = msg.split("|")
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
                balance = int(parts[3].split(":")[1])
                status_text = f"Konec kola! Dealer: {d_raw} | Vsaď znovu"

            elif msg.startswith("ERR|"):
                status_text = "Chyba: " + msg[4:]

        # 2. ZPRACOVÁNÍ VSTUPŮ UŽIVATELE (MYŠ + KLÁVESNICE)
        for event in pygame.event.get():
            if event.type == pygame.QUIT:
                running = False

            elif current_screen == "LOGIN":
                if event.type == pygame.KEYDOWN:
                    if event.key == pygame.K_BACKSPACE:
                        nickname = nickname[:-1]
                    elif event.key == pygame.K_RETURN and nickname.strip():
                        net.send_command(f"LOGIN|{nickname.strip()}")
                        net.send_command("LIST")
                    elif len(nickname) < 20 and event.unicode.isprintable():
                        nickname += event.unicode
                elif event.type == pygame.MOUSEBUTTONDOWN and event.button == 1:
                    if login_btn.collidepoint(event.pos) and nickname.strip():
                        net.send_command(f"LOGIN|{nickname.strip()}")
                        net.send_command("LIST")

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
                    elif can_bet and bet100_btn.collidepoint(event.pos):
                        net.send_command("BET|100")
                    elif can_bet and bet1000_btn.collidepoint(event.pos):
                                            net.send_command("BET|1000")
                    elif is_my_turn and hit_btn.collidepoint(event.pos):
                        net.send_command("HIT")
                    elif is_my_turn and stand_btn.collidepoint(event.pos):
                        is_my_turn = False
                        net.send_command("STAND")

        # 3. VYKRESLENÍ AKTUÁLNÍ OBRAZOVKY
        screen.fill((20, 90, 45))

        if current_screen == "LOGIN":
            title = big_font.render("BLACKJACK - PŘIHLÁŠENÍ", True, (255, 255, 255))
            screen.blit(title, title.get_rect(center=(450, 160)))
            pygame.draw.rect(screen, (255, 255, 255), input_rect, border_radius=5)
            txt_surf = font.render(nickname, True, (0, 0, 0))
            screen.blit(txt_surf, (input_rect.x + 10, input_rect.y + 8))
            draw_button(screen, font, login_btn, "Připojit")

        elif current_screen == "LOBBY":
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

            # Karty dealera a hráče
            d_lbl = font.render("Dealer:", True, (255, 255, 255))
            screen.blit(d_lbl, (100, 110))
            for idx, card in enumerate(dealer_cards):
                c_rect = pygame.Rect(100 + idx * 90, 150, 75, 110)
                draw_card(screen, card_rank_font, card_suit_font, c_rect, card)

            p_lbl = font.render("Tvoje karty:", True, (255, 255, 255))
            screen.blit(p_lbl, (100, 310))
            for idx, card in enumerate(player_cards):
                c_rect = pygame.Rect(100 + idx * 90, 350, 75, 110)
                draw_card(screen, card_rank_font, card_suit_font, c_rect, card)

            # Akční tlačítka podle fáze hry
            if can_bet:
                draw_button(screen, font, bet100_btn, "Vsadit 100", (200, 150, 30))
                draw_button(screen, font, bet1000_btn, "Vsadit 1000", (200, 150, 30))
            elif is_my_turn:
                draw_button(screen, font, hit_btn, "HIT", (40, 150, 60))
                draw_button(screen, font, stand_btn, "STAND", (180, 60, 60))

        # Stavový řádek dole na každé obrazovce
        st_surf = font.render(status_text, True, (230, 230, 230))
        screen.blit(st_surf, (30, 610))

        pygame.display.flip()
        clock.tick(60)

    pygame.quit()

if __name__ == "__main__":
    main()