import socket
import threading
import queue

class NetworkClient:
    def __init__(self, host, port):
        self.sock = socket.socket(socket.AF_INET, socket.SOCK_STREAM)
        self.msg_queue = queue.Queue()
        self.running = False
        self.host = host
        self.port = port

    def connect(self):
        self.sock.connect((self.host, self.port))
        self.running = True
        # Spustíme vlákno pro příjem zpráv na pozadí (daemon=True ukončí vlákno při zavření okna)
        thread = threading.Thread(target=self._receive_loop, daemon=True)
        thread.start()

    def send_command(self, cmd: str):
        # Vždy přidáme \n, aby C server věděl, kde příkaz končí
        if not cmd.endswith("\n"):
            cmd += "\n"
        try:
            self.sock.sendall(cmd.encode("utf-8"))
        except OSError as e:
            print(f"Chyba při odesílání: {e}")

    def _receive_loop(self):
        buffer = ""
        while self.running:
            try:
                data = self.sock.recv(1024)
                if not data:
                    # Server ukončil spojení
                    self.msg_queue.put("DISCONNECTED")
                    break
                
                buffer += data.decode("utf-8", errors="replace")
                
                # Rozsekáme buffer po celých řádcích (stejná logika jako v C serveru)
                while "\n" in buffer:
                    line, buffer = buffer.split("\n", 1)
                    line = line.strip()
                    if line:
                        self.msg_queue.put(line)
            except OSError:
                break
