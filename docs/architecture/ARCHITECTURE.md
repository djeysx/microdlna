# Document d'architecture — MicroDLNA

**Version :** 1.2  
**Projet :** MicroDLNA  
**Date :** 2026

---

## 1. Vue d’ensemble

MicroDLNA est un serveur **DLNA/UPnP-AV** monolithique en C (C11), compilé en un unique binaire **microdlnad**. Le modèle d’exécution est **une boucle événementielle** (select) dans le processus principal pour SSDP, acceptation HTTP et événements GENA, avec **un thread POSIX par connexion HTTP** qui lit, traite et répond à la requête (Browse, descriptions, abonnements, transfert de fichiers). La boucle principale n’attend jamais un client.

---

## 2. Principes architecturaux

- **Stateless** : aucune base de données ; le contenu est dérivé du système de fichiers à chaque requête.
- **Faible dépendance** : uniquement la libc, pthreads et les APIs socket/POSIX (pas de libxml, etc.).
- **Single process** : un processus, plusieurs threads pour les connexions HTTP simultanées.
- **Boucle select** : le thread principal gère SSDP, socket d’écoute HTTP, et descripteurs des abonnés GENA ; il ne lit ni n’écrit jamais sur une connexion HTTP.
- **Faible empreinte** : piles de threads de 256 Kio, une seule arène malloc (glibc), un seul parcours de répertoire à la fois.

---

## 3. Structure du code source

```
microdlna/
├── microdlna.c        # Point d’entrée, boucle principale, options, signaux
├── microdlna.conf     # Exemple de fichier de configuration
├── globalvars.h       # Variables globales (port, UUID, media_dir, etc.)
├── Makefile           # Build, tests unitaires et fonctionnels (VERSION défini ici)
├── gen_icon.sh        # Génération des icônes (icons/<jeu>/icons.h)
├── install.sh / uninstall.sh / microdlna.service
├── version.c / version.h  # Informations de version (compilé à l’édition de liens)
│
├── Réseau et découverte
│   ├── minissdp.c/h   # SSDP : socket réception, NOTIFY, M-SEARCH, goodbyes
│   ├── getifaddr.c/h  # Interfaces réseau, UUID, validation, reload SIGHUP
│   └── utils.c/h      # inet_ntoa_ts, url_escape, sanitise_path, safe_* 
│
├── HTTP et UPnP
│   ├── upnphttp.c/h   # Thread par connexion, parsing HTTP, routage des URLs, réponses
│   ├── httpbuf.c/h    # Lecture bufferisée de la requête (lignes d’en-tête, corps)
│   ├── upnpdescgen.c/h# Génération XML (rootDesc, ContentDir, ConnectionMgr, etc.)
│   ├── upnpsoap.c/h   # Actions SOAP : Browse, Get*Capabilities, GetProtocolInfo
│   ├── upnpevents.c/h # GENA : SUBSCRIBE/UNSUBSCRIBE, file descriptors, timeouts
│   ├── microdlnapath.h# Constantes des chemins HTTP (ROOTDESC_PATH, etc.)
│   └── xmlregex.c/h   # Extraction nom/valeur du corps SOAP (via httpbuf)
│
├── Contenu et médias
│   ├── mediadir.c/h   # chdir_to_media_dir, realpath(media_dir)
│   ├── dirlist.c/h    # Listing répertoire, content_entry, tri, MIME
│   ├── mime.c/h       # Table d’extensions → type MIME (audio/video/image/text)
│   ├── sendfile.c/h   # Envoi fichier (sendfile ou read/write)
│   └── icons/<jeu>/icons.h  # Données des icônes (jeu choisi par ICON=, « clap » par défaut)
│
├── Entrées/sorties et concurrence
│   ├── stream.c/h     # Stream wrapper autour d’un fd (buffer, printf, chunk)
│   ├── threads.c/h    # create_thread (plafond connexions), slots de transfert, wait_for_threads
│   └── log.c/h        # Niveaux de log, sortie fichier/console
│
├── Tests unitaires
│   └── tests/
│       ├── support/       # harness maison (TEST(), assertions, stubs, helpers)
│       ├── test_*.c       # un fichier par module testé (docs/dev/tests/UNIT_TESTS.md)
│       └── functional/    # tests de bout en bout sur le binaire (ftest_*.c,
│                          #   docs/dev/tests/FUNCTIONAL_TESTS.md)
│
└── Documentation / déploiement
    ├── microdlna.pod  # Source de la page man
    └── docs/
        ├── CONFIGURATION.md, INSTALLATION.md, TROUBLESHOOTING.md, Icons.md
        └── dev/
            ├── architecture/  # ARCHITECTURE.md, SPEC_FONCTIONNELLE.md, ECHANGES_RESEAU.md
            ├── tests/         # UNIT_TESTS.md, FUNCTIONAL_TESTS.md
            └── perf/          # analyses de performance
```

---

## 4. Flux d’exécution

### 4.1 Démarrage (`microdlna.c`)

1. **Parse** des options (ligne de commande puis éventuel fichier `-f`).
2. **Initialisation** : UUID par défaut si absent, nom convivial (hostname), vérification de `media_dir` obligatoire.
3. **Sockets** :
   - `open_ssdp_receive_socket()` → socket UDP pour SSDP (réception sur 239.255.255.250:1900).
   - `open_and_conf_http_socket(port)` → socket TCP d’écoute HTTP (`SO_REUSEADDR`).
4. **Démon** : ouverture du fichier PID ; si pas `--foreground` / `--debug` / `--mode-systemd`, fork + setsid, écriture du PID.
5. **Threads** : `init_threads()` (mutex, attributs pthread détachés, pile de 256 Kio, `M_ARENA_MAX`). Fait après le fork, car les threads ne survivent pas à un fork.
6. **Signaux** : `set_signal_handlers()` crée le *signal pipe* ; SIGTERM/SIGINT → arrêt, SIGHUP → rechargement des interfaces, SIGPIPE ignoré. Les gestionnaires se bornent à noter le signal et à écrire un octet dans le pipe.
7. **Privilèges** : réduction des privilèges (`setuid`) si un utilisateur est configuré.
8. **Interfaces** : `reload_ifaces(0, sssdp)` (création des sockets d’envoi SSDP par interface) et enregistrement de `wake_main_loop` auprès de `upnpevents`.
9. **Boucle principale** (voir ci‑dessous).

### 4.2 Boucle principale (`microdlna.c`)

```
┌─────────────────────────────────────────────────────────────────┐
│  Boucle while (!quitting)                                        │
├─────────────────────────────────────────────────────────────────┤
│  1. Calcul du prochain timeout (NOTIFY SSDP, 2e salve à +200 ms). │
│  2. FD_ZERO(readset/writeset).                                   │
│  3. Ajout à readset : sssdp, shttpl, signal_pipe[0].             │
│  4. upnpevents_selectfds(&readset, &writeset, &max_fd).           │
│  5. select(max_fd+1, readset, writeset, NULL, timeout).         │
│  6. Si signal_pipe actif → drain ; SIGTERM/SIGINT → sortie de   │
│     boucle, SIGHUP → reload_ifaces(1, sssdp).                    │
│  7. upnpevents_processfds(); upnpevents_removed_timedout_subs(); │
│  8. Si sssdp actif → process_ssdp_request(sssdp).                │
│  9. Si shttpl actif → accept(), filtrage par get_interface(),    │
│     TCP_NODELAY, start_http_connection().                        │
└─────────────────────────────────────────────────────────────────┘
```

- Les **NOTIFY SSDP** sont envoyés lorsque le temps écoulé depuis le dernier envoi dépasse `notify_interval`. La salve est répétée 200 ms plus tard (UDP non fiable) au tour de boucle suivant, sans `sleep` : la boucle continue d’accepter des connexions entre-temps.
- Chaque **connexion HTTP acceptée** est refusée si son adresse n’appartient à aucune interface servie (sauf loopback), puis configurée en `TCP_NODELAY` (les en-têtes partent sans attendre Nagle) et confiée à **start_http_connection(fd, iface_ip)**, qui crée un thread détaché. Si le plafond de threads est atteint, la connexion est fermée immédiatement. L’IP de l’interface est copiée par le thread principal au moment de l’`accept()` : les threads ne lisent jamais la table des interfaces, réécrite sur SIGHUP.
- Le signal pipe (*self-pipe*, non bloquant) garantit que `select` se réveille même si le signal arrive juste avant d’y entrer ; il sert aussi à **réveiller la boucle** quand un thread ajoute un abonnement GENA (`upnpevents_set_wakeup`), pour que l’événement initial parte immédiatement.

### 4.3 Arrêt (`microdlna.c`)

À la sortie de la boucle : `wait_for_threads(1)` attend au plus 1 s la fin des threads de connexion ; envoi des *goodbyes* SSDP ; libération des abonnés et de la liste de notifications GENA ; fermeture des sockets et suppression du fichier PID. Si des transferts tournent encore (client à l’arrêt), le signal pipe, la table des interfaces et `media_dir` ne sont **pas** libérés, car ces threads les utilisent encore ; le processus se termine quand même.

### 4.4 Traitement d’une requête HTTP (`upnphttp.c`)

Tout ce qui suit s’exécute dans le thread de la connexion (`http_connection_thread` → `process_upnphttp_http_query`).

1. **init_upnphttp_struct** : allocation `struct upnphttp`, `sdopen(s)` pour un `stream` sur le socket, délais `SO_RCVTIMEO` et `SO_SNDTIMEO` de 20 s.
2. **Lecture** de la première ligne (méthode + chemin) via `httpbuf_readline` (lecture par blocs de 2 Kio ; les octets du corps déjà reçus restent dans `h->rbuf` pour le parseur SOAP), vérification HTTP/1.1.
3. **Parsing des en-têtes** : Content-Length, SOAPAction, Callback, SID, NT, Timeout, Range, etc.
4. **Routage par path** :
   - `GET /rootDesc.xml` → `gen_root_desc(st)`.
   - `GET /ContentDir.xml` → `send_content_directory(st)`.
   - `GET /ConnectionMgr.xml` → `send_connection_manager(st)`.
   - `GET /X_MS_MediaReceiverRegistrar.xml` → `send_x_ms_media_receiver_registrar(st)`.
   - `GET /MediaItems/...` → **send_resp_dlnafile** : `chdir_to_media_dir()` (503 en cas d’échec), prise d’un slot de transfert (`acquire_transfer_slot`, 500 si `max_connections` transferts sont en cours ou si le client en a déjà `max_connections_per_ip`), puis appel direct de `serve_file(h)`, qui fait `send_file()`, rend le slot et libère la structure.
   - `GET /icons/...` → **send_resp_icon** (données en mémoire).
   - `POST /ctl/ContentDir` (ou autre control URL) → lecture du body SOAP, dispatch par `req_soap_action` (Browse, GetSearchCapabilities, etc.).
   - SUBSCRIBE / UNSUBSCRIBE → `process_http_subscribe_upnphttp` / `process_http_un_subscribe_upnphttp` (délégué à `upnpevents`).
5. Pour les réponses de contrôle (descriptions, SOAP, icônes, abonnements), envoi des en-têtes et du corps puis **delete_upnphttp_struct**.
6. Pour le **streaming de fichier**, **serve_file** contrôle le chemin, vérifie par `stat` que c’est un fichier régulier, l’ouvre, envoie les en-têtes HTTP + DLNA, lève `SO_SNDTIMEO` (une pause DLNA peut bloquer l’envoi longtemps) puis **send_file(fd, sendfh, start, end)** et nettoie.
7. Le thread rend son slot de connexion (`decrement_thread_count`) en sortant ; c’est le seul endroit où il le fait.

---

## 5. Modules clés

### 5.1 SSDP (`minissdp.c`, `getifaddr.c`)

- **Réception** : un socket UDP lié au groupe multicast 239.255.255.250:1900, avec possibilité de restreindre les interfaces.
- **Envoi** : un socket d’envoi par interface (`lan_addr_s.snotify`) pour les NOTIFY et les réponses M-SEARCH (adresse de destination déduite de l’interface).
- **getifaddr** : liste des interfaces (`lan_addr_s`), validation UUID, `get_interface(client_addr)` pour accepter ou rejeter une connexion HTTP, `reload_ifaces` pour SIGHUP.

### 5.2 HTTP / Stream (`upnphttp.c`, `stream.c`)

- **stream** : encapsule un fd dans une structure avec buffer (BUFFER_SIZE 1024), `stream_printf`, `stream_write`, `chunk_printf` pour HTTP chunked.
- **upnphttp** : garde le `stream`, le fd, l’interface, la méthode, le path, les champs SOAP (ObjectID → remote_dirpath, StartingIndex, RequestedCount), Range, Callback/SID/NT/Timeout pour GENA.

### 5.3 SOAP et répertoire (`upnpsoap.c`, `dirlist.c`, `mediadir.c`)

- **Browse** : extraction des paramètres SOAP (ObjectID, BrowseFlag, Filter, StartingIndex, RequestedCount). ObjectID = chemin relatif sous `media_dir`. Appel à **get_directory_listing(h, &file_count)** qui fait `chdir_to_media_dir()`, `opendir(rel_dir)`, `readdir` + filtrage (fichiers cachés ignorés, MIME inconnu ignoré), tri par type puis nom, pagination. Le parcours et le tri sont sérialisés par `listing_lock` (pic mémoire d’un seul listing complet, pas de concurrence d’accès disque) ; le verrou n’est jamais tenu pendant l’écriture de la réponse. Construction de la réponse DIDL-Lite (containers + items avec res, protocolInfo, size, etc.).
- **mediadir** : `chdir_to_media_dir()` résout une fois `media_dir` en `realpath` (sous mutex) et fait `chdir(media_dir)`. Tous les threads changent vers le même chemin absolu, ce qui est sans effet de bord.

### 5.4 Génération des descriptions (`upnpdescgen.c`)

- Descriptions XML générées **à la volée** dans le `stream` : rootDesc (device, services, URLBase selon l’interface), ContentDir.xml, ConnectionMgr.xml, X_MS_MediaReceiverRegistrar.xml. Les URLs de contrôle et d’événements pointent vers l’IP de l’interface du client.

### 5.5 Transfert de fichiers (`sendfile.c`, `upnphttp.c`)

- **send_file(socketfd, sendfd, offset, end_offset)** : sur Linux utilise `sendfile()` ; sinon boucle read/write. Gère les plages (Range) et les gros fichiers (FILESIZE).
- **Sécurité** : le chemin demandé (`/MediaItems/...`) est **sanitise_path** pour éviter toute sortie hors de `media_dir`. Le chemin absolu `media_dir/chemin` est ensuite vérifié (`stat`, fichier régulier uniquement, 403 sinon) puis ouvert ; un chemin trop long donne 404.

### 5.6 Événements GENA (`upnpevents.c`)

- Abonnés stockés avec callback, SID, timeout. Le thread principal inclut leurs fd dans **select** via `upnpevents_selectfds` et traite les écritures/expirations dans `upnpevents_processfds` et `upnpevents_removed_timedout_subs`. Pas de thread dédié aux événements : l’envoi est piloté par la boucle select.
- SUBSCRIBE/UNSUBSCRIBE arrivent dans les threads de connexion : `subscriberlist` et `notifylist` sont protégées par `events_lock`, jamais tenu pendant une écriture vers un client HTTP. Après un ajout, le thread réveille la boucle principale.

### 5.7 Threads (`threads.c`)

- **create_thread(start_routine, arg)** : si `active_threads >= max_connections + CONTROL_RESERVE` (4), retourne -1 (la connexion est fermée) ; sinon `pthread_create` avec attribut DETACHED, pile de 256 Kio, et incrément du compteur. **decrement_thread_count** est appelé en fin de thread de connexion.
- **wait_for_threads(timeout_s)** : à l’arrêt, attend (condition `no_active_threads`) la fin des threads de connexion, au plus `timeout_s` secondes ; retourne le nombre de threads encore actifs.
- Taille de pile : 256 Kio (la consommation réelle est d’environ 10 Kio) ; 2 Mio sous AddressSanitizer/ThreadSanitizer, dont les frames sont bien plus grosses.
- **acquire_transfer_slot / release_transfer_slot** : plafond séparé de `max_connections` transferts simultanés, pour que la navigation reste possible quand ce plafond est atteint. Un second plafond, `max_connections_per_ip`, s'applique à chaque adresse client (table de `max_connections` entrées, sous le même verrou) : un client ne peut pas occuper tous les slots.
- **init_threads** fixe aussi `M_ARENA_MAX` à 1 (glibc) : sans cela, chaque thread obtient sa propre arène malloc et la mémoire d’un gros listing libérée dans un thread reste souvent résidente.

---

## 6. Modèle de données (concepts)

- **media_dir** : chemin absolu du répertoire publié (résolu au premier `chdir_to_media_dir`).
- **ObjectID** : identifiant de contenu = chemin relatif sous `media_dir` (chaîne vide = racine).
- **content_entry** : un élément de listing (dossier ou fichier) avec type (T_DIR / T_FILE), nom, taille, `ext_info` MIME.
- **lan_addr_s** : une interface (adresse, masque, socket notify SSDP, ifindex).
- **upnphttp** : une requête/réponse HTTP en cours (fd, stream, path, paramètres SOAP/GENA, callbacks d’action).

Il n’y a **pas de modèle persistant** : pas de base SQLite ni de cache en mémoire pour le catalogue.

---

## 7. Dépendances de compilation et d’exécution

- **Langage** : C11 (`-std=c11`).
- **Définitions** : `_GNU_SOURCE`, `_LARGEFILE_SOURCE`, `_FILE_OFFSET_BITS=64`.
- **Bibliothèques** : pthread (link `-pthread`).
- **Système** : sockets BSD, `select()`, `sendfile()` (Linux ; sinon émulation read/write), `realpath`, `getpwnam`, `getpwuid`, `dirent`, `stat`/`fstatat`, etc.
- **Build** : GNU make (liste des `.c` via `$(wildcard)`, dépendances d’en-têtes via `-MMD -MP`).
- **Page man** : `pod2man` pour générer `microdlnad.8` à partir de `microdlna.pod`.

---

## 8. Diagramme de déploiement (logique)

```
                    ┌──────────────────────────────────────┐
                    │           Processus microdlnad        │
                    │  ┌────────────────────────────────┐  │
                    │  │  Thread principal               │  │
                    │  │  - select(ssdp, http_listen,    │  │
                    │  │    event fds)                   │  │
                    │  │  - SSDP recv / NOTIFY          │  │
                    │  │  - accept() HTTP                │  │
                    │  │  - start_http_connection()      │  │
                    │  └────────────────────────────────┘  │
                    │  ┌────────────────────────────────┐  │
                    │  │  Threads workers (détachés)      │  │
                    │  │  - un par connexion HTTP        │  │
                    │  │  - parse, Browse, XML, GENA,    │  │
                    │  │    serve_file()                 │  │
                    │  │  - max_connections transferts   │  │
                    │  │    + 4 de réserve               │  │
                    │  └────────────────────────────────┘  │
                    └──────────────────────────────────────┘
                      │                    │
                      ▼                    ▼
              UDP 239.255.255.250:1900   TCP port (défaut 2800)
              (SSDP)                     (HTTP / SOAP / streaming)
                      │                    │
                      ▼                    ▼
              Clients DLNA (M-SEARCH)    Clients (GET/POST, GET /MediaItems/...)
```

---

## 9. Évolutions et contraintes d’évolution

- **Scalabilité** : limitée par le nombre de threads (`max_connections` + 4) et par l’absence de cache (chaque Browse refait un `opendir`/`readdir`, un seul à la fois).
- **Sécurité** : renforcement possible (HTTPS, contrôle d’accès par client) nécessiterait des couches supplémentaires (proxy, ou intégration TLS).
- **Fonctionnalités** : ajout de recherche ou de tri impliquerait un index ou un cache (en contradiction avec le choix « stateless » actuel).

Ce document décrit l’état actuel du code ; il peut être mis à jour en cas de refactor ou d’ajout de modules.
