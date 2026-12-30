import socket
import threading
import queue

class NetworkClient:
    def __init__(self, host, port):
        self.host = host
        self.port = port
        self.sock = None
        self.msg_queue = queue.Queue()
        self.running = False
        self.connected = False

    def connect(self):
        # Při reconnectu musíme vždy vytvořit nový socket
        try:
            self.sock = socket.socket(socket.AF_INET, socket.SOCK_STREAM)
            self.sock.connect((self.host, self.port))
            self.running = True
            self.connected = True
            # Spustíme vlákno pro příjem zpráv na pozadí (daemon=True ukončí vlákno při zavření okna)
            thread = threading.Thread(target=self._receive_loop, daemon=True)
            thread.start()
            return True
        except OSError as e:
            print(f"Chyba při připojování: {e}")
            self.connected = False
            self.running = False
            if self.sock:
                try:
                    self.sock.close()
                except OSError:
                    pass
                self.sock = None
            return False

    def disconnect(self):
        self.running = False
        self.connected = False
        if self.sock:
            try:
                self.sock.close()
            except OSError:
                pass
            self.sock = None

    def send_command(self, cmd: str):
        if not self.connected or self.sock is None:
            return False
        # Vždy přidáme \n, aby C server věděl, kde příkaz končí
        if not cmd.endswith("\n"):
            cmd += "\n"
        try:
            self.sock.sendall(cmd.encode("utf-8"))
            return True
        except OSError as e:
            print(f"Chyba při odesílání: {e}")
            self.connected = False
            self.running = False
            return False

    def _receive_loop(self):
        buffer = ""
        try:
            while self.running:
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
            self.msg_queue.put("DISCONNECTED")
        finally:
            self.connected = False
            self.running = False
            if self.sock:
                try:
                    self.sock.close()
                except OSError:
                    pass
                self.sock = None