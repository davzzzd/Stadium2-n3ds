"""Traducción japonesa del menú del port (versión japonesa).

Clave: el texto inglés de port/full/menu/ps2_menu_i18n.h. Genera
port/full/menu/ps2_menu_i18n_ja.h (tabla inglés -> japonés) y la lista de
caracteres que necesita la fuente (port/build/menu-ja-chars.txt).

Los %s, %d, %u y %.*s van en el mismo orden que en inglés (printf no
reordena argumentos).

Uso: python port/tools/menu_ja.py
"""
import pathlib
import re

JA = {
    "LANGUAGE": "言語",
    "AUTO START": "オートスタート",
    "FPS": "FPS",
    "LOG": "ログ",
    "Switch between English, Spanish, French, German and Italian.": "言語を切り替えます。",
    "The game opens directly next time, skipping this menu.": "次回からこのメニューをとばして、すぐにゲームを始めます。",
    "Lets you see the game's performance on the bottom screen.": "下の画面にゲームの動作速度を表示します。",
    "Saves detailed logs to the SD card to help find problems. Leave it off for normal play.":
        "問題を調べるための記録をSDカードに保存します。ふだんはオフにしてください。",
    "Choose an option.": "項目を選んでください。",
    "Press A to change the language.": "Aボタンで言語を変更します。",
    "Use left and right to choose a language.": "左右で言語を選んでください。",
    "Changing language": "言語を変更中",
    "Done!": "完了！",
    "baserom-es/-fr/-de/-it.z64 not found.": "baserom-es/-fr/-de/-it.z64が見つかりません。",
    "START": "スタート",
    "RESUME": "つづける",
    "SUNDAY": "日曜日",
    "MONDAY": "月曜日",
    "TUESDAY": "火曜日",
    "WEDNESDAY": "水曜日",
    "THURSDAY": "木曜日",
    "FRIDAY": "金曜日",
    "SATURDAY": "土曜日",
    "Red": "赤",
    "Blue": "青",
    "Yellow": "ピカチュウ",
    "Gold": "金",
    "Silver": "銀",
    "Crystal": "クリスタル",
    "VC save found. Please add a ROM of the same version to the SD card.":
        "VCのセーブがあります。同じバージョンのROMをSDカードに入れてください。",
    "ROM not found on the SD card.": "SDカードにROMがありません。",
    "Connecting": "接続中",
    "%s uses an SD save: your VC save is the %s edition. Add a %s ROM to the SD card to use it.":
        "%sはSDのセーブを使っています。VCのセーブは%s版です。使うには%sのROMをSDカードに入れてください。",
    "%s uses an SD save, not your VC. Remove and connect to use the VC.":
        "%sはVCではなくSDのセーブを使っています。VCを使うには外してから接続してください。",
    "Save %d of %d. Switch with Y.": "セーブ %d/%d。Yボタンで切り替えます。",
    # Dos Transfer Paks (P1 y P2) en el carrusel
    "P%d. Save %d of %d. B removes it.": "P%d。セーブ %d/%d。Bボタンで外します。",
    "Save %d of %d. Switch with Y. A connects it as P%d.": "セーブ %d/%d。Yボタンで切り替え、AボタンでP%dに接続します。",
    "Connected as P1 and P2. B removes P2.": "P1とP2に接続しました。BボタンでP2を外します。",
    "Connected as P%d. A connects another save as P%d.": "P%dに接続しました。AボタンでほかのセーブをP%dに接続します。",
    "Connected as P%d. Press B to remove it.": "P%dに接続しました。Bボタンで外します。",
    "P1 and P2 are in use. Remove one: B on its cartridge.": "P1とP2は使用中です。外すカートリッジを選んでBボタンを押してください。",
    "Press A or tap the cartridge to connect it as P%d.": "Aボタンかカートリッジにタッチで、P%dに接続します。",
    "Connected as P1.": "P1に接続しました。",
    "Connected as P2.": "P2に接続しました。",
    "P1 removed.": "P1を外しました。",
    "P2 removed.": "P2を外しました。",
    "That save is in P1. Switch with Y.": "そのセーブはP1に入っています。Yボタンで切り替えてください。",
    "That save is in P2. Switch with Y.": "そのセーブはP2に入っています。Yボタンで切り替えてください。",
    "Cartridges can't be changed during netplay.": "ネット対戦中はカートリッジを変えられません。",
    "Netplay uses one Transfer Pak. Remove P1 or P2 in the cartridge tab first.":
        "ネット対戦の64GBパックは1つだけです。カートリッジのタブでP1かP2を外してください。",
    "SD SAVE, NOT YOUR VC": "VCではなくSDのセーブ",
    "No compatible ROM found.": "使えるROMが見つかりません。",
    "Search stopped.": "検索を止めました。",
    "Searching for ROMs and VC saves...": "ROMとVCのセーブを検索中…",
    "Loading the game...": "ゲームを読み込み中…",
    "Pak %u: could not save. The previous save is kept.": "パック%u：保存できませんでした。前のセーブはそのままです。",
    "Data saved": "保存しました",
    "Pak %u: the game clock changed, so the save stays on the SD card, not your VC.":
        "パック%u：ゲームの時計が変わったので、VCではなくSDカードに保存します。",
    "A saved cartridge could not be connected.": "前回のカートリッジを接続できませんでした。",
    "Could not start search.": "検索を始められませんでした。",
    "Could not write the save.": "セーブを書きこめませんでした。",
    "Selected ROM not found.": "選んだROMが見つかりません。",
    "Could not connect. See dump/full-diagnostic.log.": "接続できませんでした。dump/full-diagnostic.logを見てください。",
    "Save not found.": "セーブが見つかりません。",
    "Cancel the connection first.": "先に接続をキャンセルしてください。",
    "Wait for the cartridge to connect.": "カートリッジの接続を待ってください。",
    "NETPLAY": "ネット対戦",
    "Enable": "オン",
    "Disable": "オフ",
    "Connected": "接続中",
    "Disconnected": "未接続",
    "Set server": "サーバー設定",
    "Disable closes the connection.": "オフにすると接続を切ります。",
    "ROOMS": "ルーム",
    "HOST": "ホスト",
    "HOSTED BY": "ホスト",
    "JOIN": "参加",
    "See who is in a waiting room.": "待っているルームを見ます。",
    "Open a public, private or local room.": "公開・非公開・ローカルのルームを作ります。",
    "Play with a 3DS on your home network: type the address shown on its screen.":
        "同じネットワークの3DSと遊びます。その画面に出ているアドレスを入力してください。",
    "Join": "参加",
    "Join?": "参加する？",
    "Private": "非公開",
    "Public": "公開",
    "Local": "ローカル",
    "Back": "もどる",
    "Cancel": "キャンセル",
    "Refresh": "更新",
    "Go back": "もどる",
    "Yes": "はい",
    "No": "いいえ",
    "This room is full.": "このルームは満員です。",
    "This room plays in another language.": "このルームは別の言語で遊んでいます。",
    "This room uses another ROM or port version.": "このルームは別のROMかバージョンを使っています。",
    "Loading rooms...": "ルームを読み込み中…",
    "PUBLIC ROOMS": "公開ルーム",
    "%d ROOM": "%dルーム",
    "%d ROOMS": "%dルーム",
    "%u PLAYER ONLINE": "オンライン %u人",
    "%u PLAYERS ONLINE": "オンライン %u人",
    "The server isn't responding. Check it with X.": "サーバーが応答しません。Xボタンで確認してください。",
    "Press X and enter a server.": "Xボタンを押してサーバーを入力してください。",
    "Choose a room to join": "参加するルームを選んでください",
    "PASSWORD": "パスワード",
    "PASSWORD  %s": "パスワード  %s",
    "ADDRESS": "アドレス",
    "No Wi-Fi": "Wi-Fiなし",
    "NAME": "名前",
    "Type it": "入力",
    "TYPE": "種類",
    "PORT": "ポート",
    "Set up your room": "ルームを設定してください",
    "Confirm": "決定",
    "Enter the host's address": "ホストのアドレスを入力してください",
    "CREATE ROOM": "ルームを作る",
    "DIRECT CONNECT": "直接接続",
    "For a 3DS hosting a local game.": "ローカルでホストしている3DSに接続します。",
    "It will appear in the public room list.": "公開ルームのリストに表示されます。",
    "It will be hidden. Share its name and password.": "リストに表示されません。名前とパスワードを教えてください。",
    "Play with someone on your same Wi-Fi network.": "同じWi-Fiの人と遊びます。",
    "Joining %s": "%sに参加中",
    "Connecting to %s": "%sに接続中",
    "Loading the game": "ゲームを読み込み中",
    "Waiting for host": "ホストを待っています",
    "Waiting for a player": "プレイヤーを待っています",
    "Sharing saves": "セーブを共有中",
    "Waiting for players...": "プレイヤーを待っています…",
    "Your address: %s : %u": "アドレス：%s : %u",
    "Private room: %s": "非公開ルーム：%s",
    "Room: %s": "ルーム：%s",
    "P1": "P1",
    "P2": "P2",
    "Waiting": "待機中",
    "Connecting...": "接続中…",
    "Waiting%.*s": "待機中%.*s",
    "LOADING": "読み込み中",
    "READY": "OK",
    "NOT READY": "まだ",
    "Leave": "退出",
    "Ready": "OK",
    "BOTH PLAYERS READY!": "ふたりとも準備OK！",
    "LOADING THE GAME...": "ゲームを読み込み中…",
    "WAITING FOR PLAYERS...": "プレイヤーを待っています…",
    "PRIVATE ROOM": "非公開ルーム",
    "ROOM": "ルーム",
    "YOUR ADDRESS": "あなたのアドレス",
    "NOT CONNECTED": "未接続",
    "JOINING ROOM...": "ルームに参加中…",
    "CONNECTING...": "接続中…",
    "Cancelled.": "キャンセルしました。",
    "You left the lobby.": "ロビーから退出しました。",
    "Player 2 left. Waiting for another player.": "プレイヤー2が退出しました。ほかのプレイヤーを待っています。",
    "Lost connection to player 2. Waiting for another player.": "プレイヤー2との接続が切れました。ほかのプレイヤーを待っています。",
    "The connection was lost.": "接続が切れました。",
    "The host left the room.": "ホストがルームから退出しました。",
    "Name the room first.": "先にルームの名前を決めてください。",
    "Netplay can only be set up before the game starts.": "ネット対戦はゲームを始める前にしか設定できません。",
    "No Wi-Fi connection.": "Wi-Fiに接続していません。",
    "No Wi-Fi: turn it on to host.": "Wi-Fiがオフです。ホストするにはオンにしてください。",
    "Set a server first.": "先にサーバーを設定してください。",
    "Online play is not available.": "オンライン対戦は使えません。",
    "Enter an address like 192.168.1.20.": "192.168.1.20のようにアドレスを入力してください。",
    "That room is full.": "そのルームは満員です。",
    "That room uses another ROM, save or Transfer Paks.": "そのルームは別のROM・セーブ・64GBパックを使っています。",
    "The password must be 4 digits.": "パスワードは4けたの数字です。",
    "Use a port from 1024 to 65535.": "ポートは1024から65535までです。",
    "Type the host's address first.": "先にホストのアドレスを入力してください。",
    "Use letters without accents.": "アクセントのない文字を使ってください。",
    "%s joined the room": "%sがルームに参加しました",
    "Type message...": "メッセージを入力…",
    "Shift": "Shift",
    "Del": "Del",
    "space": "space",
    "You left the room": "ルームから退出しました",
    "Player left the room": "プレイヤーが退出しました",
    "Connection lost": "接続が切れました",
    "Session ended": "セッション終了",
    "%s left the room": "%sが退出しました",
    "OUT OF SYNC": "同期ずれ",
    "The game will restart in %d": "%d秒後にゲームを再起動します",
    "The GB Tower isn't": "GBビルは",
    "available online.": "オンラインでは使えません。",
    "Chat is off.": "チャットはオフです。",
    "This room has no chat.": "このルームはチャットなしです。",
    "CHAT": "チャット",
    "Text": "テキスト",
    "Stickers": "スタンプ",
    "Off": "オフ",
    "The other player": "相手",
    "%s turned the chat off and won't see your messages.": "%sはチャットをオフにしたので、メッセージは届きません。",
    "Tap here to say hi!": "タッチしてあいさつしよう！",
    "Tap again": "もう一度タッチ",
    "SPEED": "スピード",
    "Menu": "メニュー",
    "AVERAGE": "平均",
    # Fuera de la tabla de los otros idiomas (se quedaban en inglés).
    "RED": "赤", "BLUE": "青", "YELLOW": "ピカチュウ", "GOLD": "金", "SILVER": "銀", "CRYSTAL": "クリスタル",
    "ROM and save found.": "ROMとセーブが見つかりました。",
    "ROM found.": "ROMが見つかりました。",
    "SD card": "SDカード",
    "Virtual Console": "バーチャルコンソール",
    "Virtual Console (SD copy)": "バーチャルコンソール（SDのコピー）",
    "FULL": "全画面",
    "Player": "プレイヤー",
    "Room name": "ルームの名前",
    "Private room name": "非公開ルームの名前",
    "Room password (4 digits)": "ルームのパスワード（4けた）",
    "Password, 4 digits (empty if none)": "パスワード（4けた、なければ空欄）",
    "Password, 4 digits (empty: none)": "パスワード（4けた、空欄でなし）",
    "Host address, e.g. 192.168.1.20": "ホストのアドレス（例：192.168.1.20）",
    "Server address (name or IP, :port optional)": "サーバーのアドレス（名前かIP、:ポートは省略可）",
    "UDP port (7700)": "UDPポート（7700）",
}
# Fuera de la tabla: saludos (ps2_tpak_view.h) e idiomas de una partida VC.
EXTRA = ["おはよう！", "こんにちは！", "こんばんは！", "英語", "スペイン語", "フランス語", "ドイツ語", "イタリア語", "日本語"]

SPEC = re.compile(r"%(?:\.\*)?[sdu]")


def c_string(text):
    return '"' + text.replace("\\", "\\\\").replace('"', '\\"') + '"'


def main():
    root = pathlib.Path(__file__).resolve().parents[2]
    src = (root / "port/full/menu/ps2_menu_i18n.h").read_text(encoding="utf-8")
    a = src.index("tpak_i18n[][5] = {")
    src = src[a:src.index("\n};", a)]
    keys = re.findall(r'^\s*\{\s*("(?:[^"\\]|\\.)*")', src, re.M)
    keys = [eval(k) for k in keys]
    missing = [k for k in keys if k not in JA]
    if missing:
        raise SystemExit("Sin traducir: " + repr(missing[:10]))
    for en, ja in JA.items():
        if SPEC.findall(en) != SPEC.findall(ja):
            raise SystemExit(f"Formato distinto: {en!r} / {ja!r}")
    lines = ["/* Generado por port/tools/menu_ja.py: el menú del port en japonés (versión",
             " * japonesa). Inglés -> japonés; tpak_tr busca aquí con TPAK_UI_JA. */",
             "#ifndef PS2_MENU_I18N_JA_H", "#define PS2_MENU_I18N_JA_H",
             "static const char* const tpak_i18n_ja[][2] = {"]
    for en, ja in JA.items():
        lines.append(f"    {{ {c_string(en)}, {c_string(ja)} }},")
    lines += ["};", "#endif", ""]
    (root / "port/full/menu/ps2_menu_i18n_ja.h").write_text("\n".join(lines), encoding="utf-8")
    chars = sorted({c for t in list(JA.values()) + EXTRA for c in t if ord(c) > 0xFF})
    out = root / "port/build/menu-ja-chars.txt"
    out.parent.mkdir(parents=True, exist_ok=True)
    out.write_text("".join(chars), encoding="utf-8")
    print(f"{len(JA)} textos, {len(chars)} caracteres japoneses")


if __name__ == "__main__":
    main()
