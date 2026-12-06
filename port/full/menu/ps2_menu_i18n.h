/* Traducciones del menú del port: español, italiano, francés y alemán (el
 * inglés es la clave; columnas en el orden de TPAK_UI_*). El menú sigue al
 * idioma del juego (LANGUAGE en las opciones), ya cargada su ROM.
 *
 * pix_text, pix_width, pix_paragraph_n, pix_text_scaled y tpak_typed traducen
 * solos el texto entero que reciben (tpak_tr); los textos con formato se
 * traducen antes de snprintf con el mismo tpak_tr, y sus argumentos (el
 * nombre de la edición, el idioma de una partida VC...) también.
 * Para añadir un texto: una fila más, con la clave igual que en el código. */
#ifndef PS2_MENU_I18N_H
#define PS2_MENU_I18N_H
#include <stdbool.h>
#include <string.h>

enum { TPAK_UI_EN, TPAK_UI_ES, TPAK_UI_IT, TPAK_UI_FR, TPAK_UI_DE, TPAK_UI_JA };
#include "ps2_menu_i18n_ja.h"   /* versión japonesa */
static int tpak_ui_lang = TPAK_UI_EN;
/* El idioma del juego tal cual (PS2_LANG_*: en, es, fr, de, it), para lo poco
 * que está en los cinco, como los saludos de los stickers. */
static int tpak_game_lang;

static const char* const tpak_i18n[][5] = {
    /* Opciones */
    { "LANGUAGE", "IDIOMA", "LINGUA", "LANGUE", "SPRACHE" },
    { "AUTO START", "AUTOINICIO", "AUTOAVVIO", "DÉMARRAGE AUTO", "AUTOSTART" },
    { "FPS", "FPS", "FPS", "FPS", "FPS" },
    { "LOG", "LOG", "LOG", "LOG", "LOG" },
    { "Switch between English, Spanish, French, German and Italian.",
      "Cambia entre Inglés, Español, Francés, Alemán e Italiano.",
      "Passa tra Inglese, Spagnolo, Francese, Tedesco e Italiano.",
      "Choisis entre Anglais, Espagnol, Français, Allemand et Italien.",
      "Wechselt zwischen Englisch, Spanisch, Französisch, Deutsch und Italienisch." },
    { "The game opens directly next time, skipping this menu.",
      "La próxima vez el juego se abrirá directamente, sin pasar por este menú.",
      "La prossima volta il gioco si aprirà direttamente, saltando questo menu.",
      "La prochaine fois, le jeu s'ouvrira directement, sans passer par ce menu.",
      "Beim nächsten Mal startet das Spiel direkt, ohne dieses Menü." },
    { "Lets you see the game's performance on the bottom screen.",
      "Permite ver el rendimiento del juego en la pantalla inferior.",
      "Permette di vedere le prestazioni del gioco sullo schermo inferiore.",
      "Permet de voir les performances du jeu sur l'écran du bas.",
      "Zeigt die Leistung des Spiels auf dem unteren Bildschirm." },
    { "Saves detailed logs to the SD card to help find problems. Leave it off for normal play.",
      "Guarda registros detallados en la SD para ayudar a encontrar problemas. Déjalo desactivado para jugar normalmente.",
      "Salva registri dettagliati sulla SD per aiutare a trovare problemi. Lascialo disattivato per giocare normalmente.",
      "Enregistre des journaux détaillés sur la SD pour aider à trouver les problèmes. Laisse-le désactivé pour jouer normalement.",
      "Speichert ausführliche Protokolle auf der SD, um Fehler zu finden. Zum normalen Spielen ausgeschaltet lassen." },
    { "Choose an option.", "Elige una opción.", "Scegli un'opzione.", "Choisis une option.", "Wähle eine Option." },
    { "Press A to change the language.", "Pulsa A para cambiar el idioma.", "Premi A per cambiare lingua.", "Appuie sur A pour changer de langue.", "Drücke A, um die Sprache zu ändern." },
    { "Use left and right to choose a language.", "Elige un idioma con izquierda y derecha.", "Scegli una lingua con sinistra e destra.", "Choisis une langue avec gauche et droite.", "Wähle mit links und rechts eine Sprache." },
    { "Changing language", "Cambiando de idioma", "Cambio lingua in corso", "Changement de langue", "Sprache wird geändert" },
    { "Done!", "¡Listo!", "Fatto!", "Terminé !", "Fertig!" },
    { "baserom-es/-fr/-de/-it.z64 not found.", "No se encontró baserom-es/-fr/-de/-it.z64.", "baserom-es/-fr/-de/-it.z64 non trovato.", "baserom-es/-fr/-de/-it.z64 introuvable.", "baserom-es/-fr/-de/-it.z64 nicht gefunden." },
    /* Botón y reloj */
    { "START", "JUGAR", "GIOCA", "JOUER", "SPIELEN" },
    { "RESUME", "SEGUIR", "RIPRENDI", "REPRENDRE", "WEITER" },
    { "SUNDAY", "DOMINGO", "DOMENICA", "DIMANCHE", "SONNTAG" },
    { "MONDAY", "LUNES", "LUNEDÌ", "LUNDI", "MONTAG" },
    { "TUESDAY", "MARTES", "MARTEDÌ", "MARDI", "DIENSTAG" },
    { "WEDNESDAY", "MIÉRCOLES", "MERCOLEDÌ", "MERCREDI", "MITTWOCH" },
    { "THURSDAY", "JUEVES", "GIOVEDÌ", "JEUDI", "DONNERSTAG" },
    { "FRIDAY", "VIERNES", "VENERDÌ", "VENDREDI", "FREITAG" },
    { "SATURDAY", "SÁBADO", "SABATO", "SAMEDI", "SAMSTAG" },
    /* Ediciones (argumentos de los avisos) e idiomas de las partidas VC */
    { "Red", "Rojo", "Rossa", "Rouge", "Rot" },
    { "Blue", "Azul", "Blu", "Bleue", "Blau" },
    { "Yellow", "Amarillo", "Gialla", "Jaune", "Gelb" },
    { "Gold", "Oro", "Oro", "Or", "Gold" },
    { "Silver", "Plata", "Argento", "Argent", "Silber" },
    { "Crystal", "Cristal", "Cristallo", "Cristal", "Kristall" },
    /* Transfer Pak */
    { "VC save found. Please add a ROM of the same version to the SD card.",
      "Hay una partida de la Consola Virtual. Añade a la SD una ROM de la misma edición.",
      "Trovato un salvataggio della Virtual Console. Aggiungi alla SD una ROM della stessa versione.",
      "Sauvegarde de la Console Virtuelle trouvée. Ajoute sur la SD une ROM de la même version.",
      "Virtual-Console-Spielstand gefunden. Füge der SD eine ROM derselben Edition hinzu." },
    { "ROM not found on the SD card.", "No se encontró la ROM en la SD.", "ROM non trovata sulla SD.", "ROM introuvable sur la SD.", "ROM nicht auf der SD gefunden." },
    { "Connecting", "Conectando", "Connessione", "Connexion", "Verbinden" },
    { "%s uses an SD save: your VC save is the %s edition. Add a %s ROM to the SD card to use it.",
      "%s usa una partida de la SD: tu partida de la Consola Virtual es de la edición en %s. Añade a la SD una ROM en %s para usarla.",
      "%s usa un salvataggio della SD: il tuo salvataggio della Virtual Console è della versione in %s. Aggiungi alla SD una ROM in %s per usarlo.",
      "%s utilise une sauvegarde de la SD : ta sauvegarde de la Console Virtuelle est en %s. Ajoute sur la SD une ROM en %s pour l'utiliser.",
      "%s nutzt einen SD-Spielstand: dein Virtual-Console-Spielstand ist auf %s. Füge der SD eine ROM auf %s hinzu, um ihn zu nutzen." },
    { "%s uses an SD save, not your VC. Remove and connect to use the VC.",
      "%s usa una partida de la SD, no la de la Consola Virtual. Quítalo y conéctalo de nuevo para usar la de la Consola Virtual.",
      "%s usa un salvataggio della SD, non quello della Virtual Console. Rimuovilo e ricollegalo per usare quello della Virtual Console.",
      "%s utilise une sauvegarde de la SD, pas celle de la Console Virtuelle. Retire-la et reconnecte-la pour utiliser la Console Virtuelle.",
      "%s nutzt einen SD-Spielstand, nicht den der Virtual Console. Entferne und verbinde es erneut, um die Virtual Console zu nutzen." },
    { "Save %d of %d. Switch with Y.", "Partida %d de %d. Cambia con Y.", "Salvataggio %d di %d. Cambia con Y.", "Sauvegarde %d sur %d. Y pour changer.", "Spielstand %d von %d. Wechsel mit Y." },
    /* Dos Transfer Paks (P1 y P2) en el carrusel */
    { "P%d. Save %d of %d. B removes it.", "P%d. Partida %d de %d. B la quita.", "P%d. Salvataggio %d di %d. B lo rimuove.", "P%d. Sauv. %d sur %d. B la retire.", "P%d. Stand %d von %d. B entfernt." },
    { "Save %d of %d. Switch with Y. A connects it as P%d.", "Partida %d de %d. Cambia con Y. A la conecta como P%d.", "Salvataggio %d di %d. Cambia con Y. A lo collega come P%d.", "Sauvegarde %d sur %d. Y pour changer. A la connecte en P%d.", "Spielstand %d von %d. Wechsel mit Y. A verbindet ihn als P%d." },
    { "Connected as P1 and P2. B removes P2.", "Conectado como P1 y P2. B quita el P2.", "Collegato come P1 e P2. B rimuove P2.", "Connectée en P1 et P2. B retire P2.", "Als P1 und P2 verbunden. B entfernt P2." },
    { "Connected as P%d. A connects another save as P%d.", "Conectado como P%d. A conecta otra partida como P%d.", "Collegato come P%d. A collega un altro salvataggio come P%d.", "Connectée en P%d. A connecte une autre sauvegarde en P%d.", "Als P%d verbunden. A verbindet einen anderen Spielstand als P%d." },
    { "Connected as P%d. Press B to remove it.", "Conectado como P%d. Pulsa B para quitarlo.", "Collegato come P%d. Premi B per rimuoverlo.", "Connectée en P%d. B pour la retirer.", "Als P%d verbunden. B entfernt es." },
    { "P1 and P2 are in use. Remove one: B on its cartridge.", "P1 y P2 están ocupados. Quita uno: B sobre su cartucho.", "P1 e P2 sono occupati. Rimuovine uno: B sulla sua cartuccia.", "P1 et P2 sont occupés. Retires-en un : B sur sa cartouche.", "P1 und P2 sind belegt. Entferne eins: B auf seinem Modul." },
    { "Press A or tap the cartridge to connect it as P%d.", "Pulsa A o toca el cartucho para conectarlo como P%d.", "Premi A o tocca la cartuccia per collegarla come P%d.", "A ou touche la cartouche pour la connecter en P%d.", "A oder Modul antippen, um es als P%d zu verbinden." },
    { "Connected as P1.", "Conectado como P1.", "Collegato come P1.", "Connectée en P1.", "Als P1 verbunden." },
    { "Connected as P2.", "Conectado como P2.", "Collegato come P2.", "Connectée en P2.", "Als P2 verbunden." },
    { "P1 removed.", "P1 quitado.", "P1 rimosso.", "P1 retiré.", "P1 entfernt." },
    { "P2 removed.", "P2 quitado.", "P2 rimosso.", "P2 retiré.", "P2 entfernt." },
    { "That save is in P1. Switch with Y.", "Esa partida está en el P1. Cambia con Y.", "Quel salvataggio è nel P1. Cambia con Y.", "Cette sauvegarde est dans P1. Y pour changer.", "Dieser Spielstand ist in P1. Wechsel mit Y." },
    { "That save is in P2. Switch with Y.", "Esa partida está en el P2. Cambia con Y.", "Quel salvataggio è nel P2. Cambia con Y.", "Cette sauvegarde est dans P2. Y pour changer.", "Dieser Spielstand ist in P2. Wechsel mit Y." },
    { "Cartridges can't be changed during netplay.", "No se pueden cambiar los cartuchos durante el juego en red.", "Non si possono cambiare le cartucce durante il gioco in rete.", "Impossible de changer de cartouche pendant le jeu en ligne.", "Module können im Netzwerkspiel nicht gewechselt werden." },
    { "Netplay uses one Transfer Pak. Remove P1 or P2 in the cartridge tab first.", "El juego en red usa un solo Transfer Pak. Quita antes el P1 o el P2 en la pestaña del cartucho.", "Il gioco in rete usa un solo Transfer Pak. Prima rimuovi P1 o P2 nella scheda della cartuccia.", "Le jeu en ligne utilise un seul Transfer Pak. Retire d'abord P1 ou P2 dans l'onglet de la cartouche.", "Das Netzwerkspiel nutzt nur ein Transfer Pak. Entferne zuerst P1 oder P2 im Modul-Tab." },
    { "SD SAVE, NOT YOUR VC", "PARTIDA DE LA SD, NO DE LA CONSOLA VIRTUAL", "SALVATAGGIO SD, NON DELLA VIRTUAL CONSOLE", "SAUVEGARDE SD, PAS LA CONSOLE VIRTUELLE", "SD-SPIELSTAND, NICHT DEINE VC" },
    { "No compatible ROM found.", "No hay ninguna ROM compatible.", "Nessuna ROM compatibile trovata.", "Aucune ROM compatible trouvée.", "Keine kompatible ROM gefunden." },
    { "Search stopped.", "Búsqueda detenida.", "Ricerca interrotta.", "Recherche arrêtée.", "Suche abgebrochen." },
    { "Searching for ROMs and VC saves...", "Buscando ROM y partidas de la Consola Virtual...", "Ricerca di ROM e salvataggi della Virtual Console...", "Recherche des ROM et des sauvegardes de la Console Virtuelle...", "Suche nach ROMs und Virtual-Console-Spielständen..." },
    { "Loading the game...", "Cargando el juego...", "Caricamento del gioco...", "Chargement du jeu...", "Spiel wird geladen..." },
    { "Pak %u: could not save. The previous save is kept.", "Pak %u: no se pudo guardar. Se conserva la partida anterior.", "Pak %u: impossibile salvare. Resta il salvataggio precedente.", "Pak %u : sauvegarde impossible. L'ancienne sauvegarde est conservée.", "Pak %u: Speichern fehlgeschlagen. Der alte Spielstand bleibt erhalten." },
    { "Data saved", "Datos guardados", "Dati salvati", "Données sauvegardées", "Daten gespeichert" },
    { "Pak %u: the game clock changed, so the save stays on the SD card, not your VC.",
      "Pak %u: el reloj del juego cambió, así que la partida se queda en la SD y no en la Consola Virtual.",
      "Pak %u: l'orologio del gioco è cambiato, quindi il salvataggio resta sulla SD e non nella Virtual Console.",
      "Pak %u : l'horloge du jeu a changé, donc la sauvegarde reste sur la SD et pas dans la Console Virtuelle.",
      "Pak %u: Die Spieluhr hat sich geändert, daher bleibt der Spielstand auf der SD und nicht in der Virtual Console." },
    { "A saved cartridge could not be connected.", "No se pudo conectar un cartucho guardado.", "Impossibile collegare una cartuccia salvata.", "Impossible de connecter une cartouche enregistrée.", "Ein gespeichertes Modul konnte nicht verbunden werden." },
    { "Could not start search.", "No se pudo iniciar la búsqueda.", "Impossibile avviare la ricerca.", "Impossible de lancer la recherche.", "Suche konnte nicht gestartet werden." },
    { "Could not write the save.", "No se pudo escribir la partida.", "Impossibile scrivere il salvataggio.", "Impossible d'écrire la sauvegarde.", "Spielstand konnte nicht geschrieben werden." },
    { "Selected ROM not found.", "No se encontró la ROM elegida.", "ROM selezionata non trovata.", "ROM choisie introuvable.", "Gewählte ROM nicht gefunden." },
    { "Could not connect. See dump/full-diagnostic.log.", "No se pudo conectar. Mira dump/full-diagnostic.log.", "Impossibile collegare. Vedi dump/full-diagnostic.log.", "Connexion impossible. Voir dump/full-diagnostic.log.", "Verbindung fehlgeschlagen. Siehe dump/full-diagnostic.log." },
    { "Save not found.", "No se encontró la partida.", "Salvataggio non trovato.", "Sauvegarde introuvable.", "Spielstand nicht gefunden." },
    { "Cancel the connection first.", "Cancela antes la conexión.", "Annulla prima la connessione.", "Annule d'abord la connexion.", "Brich zuerst die Verbindung ab." },
    { "Wait for the cartridge to connect.", "Espera a que se conecte el cartucho.", "Attendi che la cartuccia si colleghi.", "Attends que la cartouche se connecte.", "Warte, bis das Modul verbunden ist." },
    /* Multiplayer */
    { "NETPLAY", "JUEGO EN RED", "GIOCO IN RETE", "JEU EN LIGNE", "NETZWERKSPIEL" },
    { "Enable", "Activar", "Attiva", "Activer", "Aktivieren" },
    { "Disable", "Desactivar", "Disattiva", "Désactiver", "Deaktivieren" },
    { "Connected", "Conectado", "Connesso", "Connecté", "Verbunden" },
    { "Disconnected", "Desconectado", "Disconnesso", "Déconnecté", "Getrennt" },
    { "Set server", "Elegir servidor", "Scegli server", "Choisir serveur", "Server wählen" },
    { "Disable closes the connection.", "Desactivar cierra la conexión.", "Disattiva chiude la connessione.", "Désactiver ferme la connexion.", "Deaktivieren trennt die Verbindung." },
    { "ROOMS", "SALAS", "STANZE", "SALONS", "ROOMS" },
    { "HOST", "CREAR", "OSPITA", "CRÉER", "HOST" },
    { "HOSTED BY", "ANFITRIÓN", "HOST", "HÔTE", "HOST" },
    { "JOIN", "UNIRSE", "ENTRA", "LOCAL", "JOIN" },
    { "See who is in a waiting room.", "Mira quién está en una sala de espera.", "Guarda chi c'è in una stanza d'attesa.", "Vois qui attend dans un salon.", "Sieh nach, wer in einem Warteraum ist." },
    { "Open a public, private or local room.", "Abre una sala pública, privada o local.", "Apri una stanza pubblica, privata o locale.", "Ouvre un salon public, privé ou local.", "Öffne einen öffentlichen, privaten oder lokalen Raum." },
    { "Play with a 3DS on your home network: type the address shown on its screen.",
      "Juega con una 3DS de tu red doméstica: escribe la dirección que aparece en su pantalla.",
      "Gioca con un 3DS della tua rete di casa: scrivi l'indirizzo mostrato sul suo schermo.",
      "Joue avec une 3DS de ton réseau : tape l'adresse affichée sur son écran.",
      "Spiele mit einem 3DS in deinem Heimnetz: Gib die Adresse ein, die auf seinem Bildschirm steht." },
    { "Join", "Entrar", "Entra", "Rejoindre", "Beitreten" },
    { "Join?", "¿Entrar?", "Entrare?", "Rejoindre ?", "Beitreten?" },
    { "Private", "Privada", "Privata", "Privé", "Privat" },
    { "Public", "Pública", "Pubblica", "Public", "Offen" },
    { "Local", "Local", "Locale", "Local", "Lokal" },
    { "Back", "Atrás", "Indietro", "Retour", "Zurück" },
    { "Cancel", "Cancelar", "Annulla", "Annuler", "Abbrechen" },
    { "Refresh", "Actualizar", "Aggiorna", "Actualiser", "Aktualisieren" },
    { "Go back", "Volver", "Indietro", "Retour", "Zurück" },
    { "Yes", "Sí", "Sì", "Oui", "Ja" },
    { "No", "No", "No", "Non", "Nein" },
    { "This room is full.", "Esta sala está llena.", "Questa stanza è piena.", "Ce salon est plein.", "Dieser Raum ist voll." },
    { "This room plays in another language.", "Esta sala juega en otro idioma.", "Questa stanza gioca in un'altra lingua.", "Ce salon joue dans une autre langue.", "In diesem Raum wird eine andere Sprache gespielt." },
    { "This room uses another ROM or port version.", "Esta sala usa otra ROM u otra versión del port.", "Questa stanza usa un'altra ROM o versione del port.", "Ce salon utilise une autre ROM ou version du port.", "Dieser Raum nutzt eine andere ROM oder Port-Version." },
    { "Loading rooms...", "Cargando salas...", "Caricamento stanze...", "Chargement des salons...", "Räume werden geladen..." },
    { "PUBLIC ROOMS", "SALAS PÚBLICAS", "STANZE PUBBLICHE", "SALONS PUBLICS", "OFFENE RÄUME" },
    { "%d ROOM", "%d SALA", "%d STANZA", "%d SALON", "%d RAUM" },
    { "%d ROOMS", "%d SALAS", "%d STANZE", "%d SALONS", "%d RÄUME" },
    { "%u PLAYER ONLINE", "%u JUGADOR EN LÍNEA", "%u GIOCATORE ONLINE", "%u JOUEUR EN LIGNE", "%u SPIELER ONLINE" },
    { "%u PLAYERS ONLINE", "%u JUGADORES EN LÍNEA", "%u GIOCATORI ONLINE", "%u JOUEURS EN LIGNE", "%u SPIELER ONLINE" },
    { "The server isn't responding. Check it with X.", "El servidor no responde. Revísalo con X.", "Il server non risponde. Controllalo con X.", "Le serveur ne répond pas. Vérifie-le avec X.", "Der Server antwortet nicht. Prüfe ihn mit X." },
    { "Press X and enter a server.", "Presiona X y escribe un servidor.", "Premi X e inserisci un server.", "Appuie sur X et entre un serveur.", "Drücke X und gib einen Server ein." },
    { "Choose a room to join", "Elige una sala", "Scegli una stanza", "Choisis un salon", "Wähle einen Raum" },
    { "PASSWORD", "CONTRASEÑA", "PASSWORD", "MOT DE PASSE", "PASSWORT" },
    { "PASSWORD  %s", "CONTRASEÑA  %s", "PASSWORD  %s", "MOT DE PASSE  %s", "PASSWORT  %s" },
    { "ADDRESS", "DIRECCIÓN", "INDIRIZZO", "ADRESSE", "ADRESSE" },
    { "No Wi-Fi", "Sin Wi-Fi", "Niente Wi-Fi", "Pas de Wi-Fi", "Kein WLAN" },
    { "NAME", "NOMBRE", "NOME", "NOM", "NAME" },
    { "Type it", "Escríbelo", "Scrivilo", "Écris-le", "Eingeben" },
    { "TYPE", "TIPO", "TIPO", "TYPE", "TYP" },
    { "PORT", "PUERTO", "PORTA", "PORT", "PORT" },
    { "Set up your room", "Prepara tu sala", "Prepara la tua stanza", "Prépare ton salon", "Richte deinen Raum ein" },
    { "Confirm", "Confirmar", "Conferma", "Confirmer", "Bestätigen" },
    { "Enter the host's address", "Escribe la dirección del anfitrión", "Inserisci l'indirizzo dell'host", "Entre l'adresse de l'hôte", "Gib die Adresse des Hosts ein" },
    { "CREATE ROOM", "CREAR SALA", "CREA STANZA", "CRÉER UN SALON", "RAUM ERSTELLEN" },
    { "DIRECT CONNECT", "CONEXIÓN DIRECTA", "CONNESSIONE DIRETTA", "CONNEXION DIRECTE", "DIREKTVERBINDUNG" },
    { "For a 3DS hosting a local game.", "Para una 3DS que aloja una partida local.", "Per un 3DS che ospita una partita locale.", "Pour une 3DS qui héberge une partie locale.", "Für einen 3DS, der ein lokales Spiel hostet." },
    { "It will appear in the public room list.", "Aparecerá en la lista pública de salas.", "Apparirà nella lista pubblica delle stanze.", "Il apparaîtra dans la liste des salons publics.", "Er erscheint in der Liste der offenen Räume." },
    { "It will be hidden. Share its name and password.", "Estará oculta. Comparte su nombre y contraseña.", "Sarà nascosta. Condividi nome e password.", "Il sera caché. Partage son nom et son mot de passe.", "Er ist versteckt. Teile Namen und Passwort." },
    { "Play with someone on your same Wi-Fi network.", "Juega con alguien de tu misma red Wi-Fi.", "Gioca con qualcuno sulla tua stessa rete Wi-Fi.", "Joue avec quelqu'un sur ton réseau Wi-Fi.", "Spiele mit jemandem in deinem WLAN." },
    { "Joining %s", "Entrando en %s", "Accesso a %s", "Connexion à %s", "Betrete %s" },
    { "Connecting to %s", "Conectando con %s", "Connessione a %s", "Connexion à %s", "Verbinde mit %s" },
    { "Loading the game", "Cargando el juego", "Caricamento del gioco", "Chargement du jeu", "Spiel wird geladen" },
    { "Waiting for host", "Esperando al anfitrión", "In attesa dell'host", "En attente de l'hôte", "Warte auf den Host" },
    { "Waiting for a player", "Esperando a un jugador", "In attesa di un giocatore", "En attente d'un joueur", "Warte auf einen Spieler" },
    { "Sharing saves", "Compartiendo partidas", "Condivisione dei salvataggi", "Partage des sauvegardes", "Spielstände werden geteilt" },
    { "Waiting for players...", "Esperando jugadores...", "In attesa dei giocatori...", "En attente des joueurs...", "Warte auf Spieler..." },
    { "Your address: %s : %u", "Tu dirección: %s : %u", "Il tuo indirizzo: %s : %u", "Ton adresse : %s : %u", "Deine Adresse: %s : %u" },
    { "Private room: %s", "Sala privada: %s", "Stanza privata: %s", "Salon privé : %s", "Privater Raum: %s" },
    { "Room: %s", "Sala: %s", "Stanza: %s", "Salon : %s", "Raum: %s" },
    { "P1", "J1", "G1", "J1", "S1" },
    { "P2", "J2", "G2", "J2", "S2" },
    { "Waiting", "Esperando", "In attesa", "En attente", "Warten" },
    { "Connecting...", "Conectando...", "Connessione...", "Connexion...", "Verbinde..." },
    { "Waiting%.*s", "Esperando%.*s", "In attesa%.*s", "En attente%.*s", "Warten%.*s" },
    { "LOADING", "CARGANDO", "CARICAMENTO", "CHARGEMENT", "LÄDT" },
    { "READY", "LISTO", "PRONTO", "PRÊT", "BEREIT" },
    { "NOT READY", "NO LISTO", "NON PRONTO", "PAS PRÊT", "NICHT BEREIT" },
    { "Leave", "Salir", "Esci", "Quitter", "Verlassen" },
    { "Ready", "Listo", "Pronto", "Prêt", "Bereit" },
    { "BOTH PLAYERS READY!", "¡LOS DOS JUGADORES LISTOS!", "ENTRAMBI I GIOCATORI PRONTI!", "LES DEUX JOUEURS SONT PRÊTS !", "BEIDE SPIELER BEREIT!" },
    { "LOADING THE GAME...", "CARGANDO EL JUEGO...", "CARICAMENTO DEL GIOCO...", "CHARGEMENT DU JEU...", "SPIEL WIRD GELADEN..." },
    { "WAITING FOR PLAYERS...", "ESPERANDO JUGADORES...", "IN ATTESA DI GIOCATORI...", "EN ATTENTE DES JOUEURS...", "WARTE AUF SPIELER..." },
    { "PRIVATE ROOM", "SALA PRIVADA", "STANZA PRIVATA", "SALON PRIVÉ", "PRIVATER RAUM" },
    { "ROOM", "SALA", "STANZA", "SALON", "RAUM" },
    { "YOUR ADDRESS", "TU DIRECCIÓN", "IL TUO INDIRIZZO", "TON ADRESSE", "DEINE ADRESSE" },
    { "NOT CONNECTED", "SIN CONEXIÓN", "NON CONNESSO", "NON CONNECTÉ", "NICHT VERBUNDEN" },
    { "JOINING ROOM...", "ENTRANDO EN LA SALA...", "ACCESSO ALLA STANZA...", "CONNEXION AU SALON...", "BETRETE RAUM..." },
    { "CONNECTING...", "CONECTANDO...", "CONNESSIONE...", "CONNEXION...", "VERBINDE..." },
    { "Cancelled.", "Cancelado.", "Annullato.", "Annulé.", "Abgebrochen." },
    { "You left the lobby.", "Saliste de la sala.", "Hai lasciato la stanza.", "Tu as quitté le salon.", "Du hast den Raum verlassen." },
    { "Player 2 left. Waiting for another player.", "El jugador 2 se fue. Esperando a otro jugador.", "Il giocatore 2 è uscito. In attesa di un altro giocatore.", "Le joueur 2 est parti. En attente d'un autre joueur.", "Spieler 2 ist gegangen. Warte auf einen anderen Spieler." },
    { "Lost connection to player 2. Waiting for another player.", "Se perdió la conexión con el jugador 2. Esperando a otro jugador.", "Persa la connessione con il giocatore 2. In attesa di un altro giocatore.", "Connexion perdue avec le joueur 2. En attente d'un autre joueur.", "Verbindung zu Spieler 2 verloren. Warte auf einen anderen Spieler." },
    { "The connection was lost.", "Se perdió la conexión.", "Connessione persa.", "La connexion a été perdue.", "Die Verbindung wurde getrennt." },
    { "The host left the room.", "El anfitrión dejó la sala.", "L'host ha lasciato la stanza.", "L'hôte a quitté le salon.", "Der Host hat den Raum verlassen." },
    { "Name the room first.", "Ponle antes un nombre a la sala.", "Dai prima un nome alla stanza.", "Donne d'abord un nom au salon.", "Gib dem Raum zuerst einen Namen." },
    { "Netplay can only be set up before the game starts.", "El juego en red solo se prepara antes de empezar la partida.", "Il gioco in rete si prepara solo prima di iniziare la partita.", "Le jeu en ligne se prépare seulement avant de lancer la partie.", "Das Netzwerkspiel lässt sich nur vor Spielbeginn einrichten." },
    { "No Wi-Fi connection.", "Sin conexión Wi-Fi.", "Nessuna connessione Wi-Fi.", "Pas de connexion Wi-Fi.", "Keine WLAN-Verbindung." },
    { "No Wi-Fi: turn it on to host.", "Sin Wi-Fi: actívalo para crear una sala.", "Nessun Wi-Fi: attivalo per ospitare.", "Pas de Wi-Fi : active-le pour héberger.", "Kein WLAN: Schalte es ein, um zu hosten." },
    { "Set a server first.", "Primero elige un servidor.", "Prima scegli un server.", "Choisis d'abord un serveur.", "Wähle zuerst einen Server." },
    { "Online play is not available.", "El juego en línea no está disponible.", "Il gioco online non è disponibile.", "Le jeu en ligne n'est pas disponible.", "Online-Spiel ist nicht verfügbar." },
    { "Enter an address like 192.168.1.20.", "Escribe una dirección como 192.168.1.20.", "Inserisci un indirizzo come 192.168.1.20.", "Entre une adresse comme 192.168.1.20.", "Gib eine Adresse wie 192.168.1.20 ein." },
    { "That room is full.", "Esa sala está llena.", "Quella stanza è piena.", "Ce salon est plein.", "Dieser Raum ist voll." },
    { "That room uses another ROM, save or Transfer Paks.", "Esa sala usa otra ROM, otra partida u otros Transfer Paks.", "Quella stanza usa un'altra ROM, un altro salvataggio o altri Transfer Pak.", "Ce salon utilise une autre ROM, une autre sauvegarde ou d'autres Transfer Paks.", "Dieser Raum nutzt eine andere ROM, einen anderen Spielstand oder andere Transfer Paks." },
    { "The password must be 4 digits.", "La contraseña debe tener 4 cifras.", "La password deve avere 4 cifre.", "Le mot de passe doit avoir 4 chiffres.", "Das Passwort muss 4 Ziffern haben." },
    { "Use a port from 1024 to 65535.", "Usa un puerto entre 1024 y 65535.", "Usa una porta tra 1024 e 65535.", "Utilise un port entre 1024 et 65535.", "Nutze einen Port von 1024 bis 65535." },
    { "Type the host's address first.", "Escribe antes la dirección del anfitrión.", "Scrivi prima l'indirizzo dell'host.", "Écris d'abord l'adresse de l'hôte.", "Gib zuerst die Adresse des Hosts ein." },
    { "Use letters without accents.", "Usa letras sin tilde.", "Usa lettere senza accenti.", "Utilise des lettres sans accents.", "Nutze Buchstaben ohne Akzente." },
    { "%s joined the room", "%s entró en la sala", "%s è entrato nella stanza", "%s a rejoint le salon", "%s ist dem Raum beigetreten" },
    /* Partida en red: el panel de la sesión y el chat */
    { "Type message...", "Escribe un mensaje...", "Scrivi un messaggio...", "Écris un message...", "Nachricht schreiben..." },
    { "Shift", "Mayús", "Maiusc", "Maj", "Umsch" },
    { "Del", "Borrar", "Canc", "Suppr", "Entf" },
    { "space", "espacio", "spazio", "espace", "Leertaste" },
    { "You left the room", "Saliste de la sala", "Hai lasciato la stanza", "Tu as quitté le salon", "Du hast den Raum verlassen" },
    { "Player left the room", "El jugador dejó la sala", "Il giocatore ha lasciato la stanza", "Le joueur a quitté le salon", "Der Spieler hat den Raum verlassen" },
    { "Connection lost", "Conexión perdida", "Connessione persa", "Connexion perdue", "Verbindung verloren" },
    { "Session ended", "Sesión terminada", "Sessione terminata", "Session terminée", "Sitzung beendet" },
    { "%s left the room", "%s dejó la sala", "%s ha lasciato la stanza", "%s a quitté le salon", "%s hat den Raum verlassen" },
    { "OUT OF SYNC", "DESINCRONIZADO", "FUORI SINCRONIA", "DÉSYNCHRONISÉ", "ASYNCHRON" },
    { "The game will restart in %d", "El juego se reiniciará en %d", "Il gioco si riavvierà tra %d", "Le jeu redémarre dans %d", "Das Spiel startet neu in %d" },
    { "The GB Tower isn't", "La Torre GB no está", "La Torre GB non è", "La Tour GB n'est pas", "Der GB-Turm ist nicht" },
    { "available online.", "disponible en línea.", "disponibile online.", "disponible en ligne.", "online verfügbar." },
    { "Chat is off.", "El chat está desactivado.", "La chat è disattivata.", "Le chat est désactivé.", "Der Chat ist aus." },
    { "This room has no chat.", "Esta sala no tiene chat.", "Questa stanza non ha la chat.", "Ce salon n'a pas de chat.", "Dieser Raum hat keinen Chat." },
    { "CHAT", "CHAT", "CHAT", "CHAT", "CHAT" },
    { "Text", "Texto", "Testo", "Texte", "Text" },
    { "Stickers", "Stickers", "Sticker", "Stickers", "Sticker" },
    { "Off", "No", "No", "Non", "Aus" },
    { "The other player", "El otro jugador", "L'altro giocatore", "L'autre joueur", "Der andere Spieler" },
    { "%s turned the chat off and won't see your messages.", "%s desactivó el chat y no verá tus mensajes.", "%s ha disattivato la chat e non vedrà i tuoi messaggi.", "%s a désactivé le chat et ne verra pas tes messages.", "%s hat den Chat ausgeschaltet und sieht deine Nachrichten nicht." },
    { "Tap here to say hi!", "¡Toca aquí para saludar!", "Tocca qui per salutare!", "Touche ici pour dire bonjour !", "Tippe hier, um Hallo zu sagen!" },
    { "Tap again", "Toca otra vez", "Tocca di nuovo", "Touche encore", "Nochmal tippen" },
    /* Torre GB con Gambatte: la barra de la pantalla inferior */
    { "SPEED", "VELOCIDAD", "VELOCITÀ", "VITESSE", "TEMPO" },
    { "Menu", "Menú", "Menu", "Menu", "Menü" },
    { "AVERAGE", "PROMEDIO", "MEDIA", "MOYENNE", "SCHNITT" },
};

/* Con tpak_tr_raw, nada se traduce: lo que escribe la gente (el chat, los
 * nombres) se dibuja tal cual aunque coincida con un texto de la tabla. */
static bool tpak_tr_raw;
/* El texto en el idioma del menú; el inglés si no está en la tabla. */
static const char* tpak_tr(const char* en) {
    if(tpak_ui_lang==TPAK_UI_EN||tpak_tr_raw||!en||!en[0])return en;
    if(tpak_ui_lang==TPAK_UI_JA) {
        for(size_t i=0;i<sizeof(tpak_i18n_ja)/sizeof(tpak_i18n_ja[0]);++i)
            if(tpak_i18n_ja[i][0][0]==en[0]&&!strcmp(tpak_i18n_ja[i][0],en))return tpak_i18n_ja[i][1];
        return en;
    }
    for(size_t i=0;i<sizeof(tpak_i18n)/sizeof(tpak_i18n[0]);++i)
        if(tpak_i18n[i][0][0]==en[0]&&!strcmp(tpak_i18n[i][0],en))return tpak_i18n[i][tpak_ui_lang];
    return en;
}
/* El idioma de una partida VC en los avisos ("English", "Spanish"...): aparte
 * de la tabla, porque "English" también es el nombre del idioma en las
 * opciones, que no se traduce. */
static const char* tpak_tr_lang(const char* en) {
    static const char* const names[5][5] = {
        { "English", "inglés", "inglese", "anglais", "Englisch" }, { "Spanish", "español", "spagnolo", "espagnol", "Spanisch" },
        { "French", "francés", "francese", "français", "Französisch" }, { "German", "alemán", "tedesco", "allemand", "Deutsch" },
        { "Italian", "italiano", "italiano", "italien", "Italienisch" },
    };
    if(tpak_ui_lang==TPAK_UI_EN||!en)return en;
    if(tpak_ui_lang==TPAK_UI_JA) {
        static const char* const ja[5]={"英語","スペイン語","フランス語","ドイツ語","イタリア語"};
        for(int i=0;i<5;++i)if(!strcmp(names[i][0],en))return ja[i];
        return en;
    }
    for(int i=0;i<5;++i)if(!strcmp(names[i][0],en))return names[i][tpak_ui_lang];
    return en;
}
#endif
