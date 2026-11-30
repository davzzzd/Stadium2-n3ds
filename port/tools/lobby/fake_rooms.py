"""fake_rooms.py servidor[:puerto] [segundos]: salas de prueba en el servidor de
salas (ps2_lobby.h), para ver la lista del menú con varias: una abierta con
contraseña, una llena y una de otro juego. Las mantiene vivas reenviando la
petición cada 5 s. Solo para pruebas locales."""
import socket, struct, sys, time

MAGIC, VERSION = 0x424C3250, 3
C_CREATE, C_JOIN, C_LEAVE = 1, 2, 5


def pad(s, n):
    return s.encode('ascii')[:n].ljust(n, b'\0')


def create(sock, to, name, password, player, game, private=False, language=0):
    msg = struct.pack('<IBBIBB', MAGIC, C_CREATE, VERSION, game, 1 if private else 0, language)
    sock.sendto(msg + pad(name, 24) + pad(password, 16) + pad(player, 16), to)


def join(sock, to, name, password, player, game):
    msg = struct.pack('<IBBI', MAGIC, C_JOIN, VERSION, game)
    sock.sendto(msg + pad(name, 24) + pad(password, 16) + pad(player, 16), to)


def main():
    host, _, port = sys.argv[1].partition(':')
    to = (host, int(port or 7800))
    seconds = float(sys.argv[2]) if len(sys.argv) > 2 else 600
    game = 0xF170F0D0   # la identidad del arnés y de Azahar en las pruebas (protocolo v2)
    rooms = [  # (nombre, contraseña, anfitrión, juego, con invitado, idioma)
        ('Stadium 2 Fun', 'pika', 'TrainerX', game, False, 0),
        ('Casual Match', '', 'Red', game, True, 0),
        ('Torneo', '', 'Azul', 0x12345678, False, 1),
        ('Tournament', '', 'Blue', 0x87654321, False, 0),
    ]
    socks = [(socket.socket(socket.AF_INET, socket.SOCK_DGRAM), socket.socket(socket.AF_INET, socket.SOCK_DGRAM)) for _ in rooms]
    end = time.time() + seconds
    while time.time() < end:
        for (a, b), (name, pw, who, g, guest, lang) in zip(socks, rooms):
            create(a, to, name, pw, who, g, False, lang)
            if guest:
                join(b, to, name, pw, 'Green', g)
        time.sleep(5)


if __name__ == '__main__':
    main()
