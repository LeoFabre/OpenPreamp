# OpenPreamp — Bela Cheat Sheet

> Stack = **moteur natif** (`native-preamp/`) + **bridge** Rust (`/opt/nexus/bridge`, :8080) + SPA.
> Sushi n'est plus dans la stack (voir le README). Le moteur natif tourne `./native-preamp -p16`.

## Connexion

```bash
ssh root@bela.local            # USB (toujours dispo)   — ou: ssh root@192.168.1.26
# password: temppwd (si demandé)
```

---

## 1. Build du moteur natif

Le moteur se construit **sur la Bela** (g++ présent, pas de Docker, pas de cross-compile) :

```bash
# copier la source puis builder on-device
scp -r native-preamp/* root@bela.local:/root/Bela/projects/native-preamp/
ssh root@bela.local 'make -C /root/Bela PROJECT=native-preamp'
```

DSP header-only dans `native-preamp/dsp/`, params dans `native-preamp/Params.h`. Pour ajouter un
ParamId : ajouter le case dans `defaultNorm()` (switch `-Wswitch`-protégé) sinon désync silencieuse.

---

## 2. Déploiement webapp (SPA + bridge)

```bash
./deploy-webapp.sh                       # build SPA + scp dist + deploy bridge + restart natif
BELA=root@192.168.1.26 ./deploy-webapp.sh
```

Le bridge est cross-buildé sur le VPS (rust:1) — voir `webapp/backend/README.md`. À la main :

```bash
scp webapp/backend/target/aarch64-unknown-linux-gnu/release/nexus-bridge root@bela.local:/opt/nexus/bridge
scp -r webapp/frontend/dist/* root@bela.local:/opt/nexus/dist/
```

---

## 3. Exécution sur Bela

```bash
~/nexus-utils/start-native.sh           # stop robuste + ./native-preamp -p16, log → /dev/shm
~/nexus-utils/start-bridge-native.sh    # SPA + gRPC-Web + REST samples + WS meters : :8080
```

### Arrêter

```bash
~/nexus-utils/stop-native.sh            # kill rename/deleted-binary-safe — JAMAIS pkill -x native-preamp
~/nexus-utils/stop-bridge.sh            # pkill -x bridge
```

> **Piège kill** : EVL renomme le thread RT (`native-preamp:N`) → `pkill -x` / `pgrep -x` / `killall`
> = no-op silencieux qui laisse le device occupé. Toujours passer par `stop-native.sh`.

### État + logs + bench

```bash
~/nexus-utils/status.sh                                  # natif + bridge + CPU + underruns + rt-tuning
tail -f /dev/shm/native-preamp.log                       # log moteur (tmpfs, JAMAIS la SD)
grep -oE 'underrunCount=[0-9]+' /dev/shm/native-preamp.log | tail -1
~/nexus-utils/bench-native.sh 16 150                     # soak underruns (0 = OK)
```

---

## 4. Contrôle (debug paramètres)

Le bridge expose l'API `sushi_rpc` en gRPC-Web sur `:8080` (compat webapp). Le moteur natif n'a pas
de gRPC : il écoute des trames de contrôle 6 octets sur `127.0.0.1:51099`.

```bash
# Snapshot complet de l'état moteur (dump 0xFFFF) via le sender de test :
python3 tools/ctrl-send-test.py          # voir le script pour le format {u16 id, f32 norm}
```

- Les noms (proc, param) ↔ ParamId sont mappés dans le bridge : `webapp/backend/src/graph_model.rs`.
- Le moteur tient `paramNorm_[_COUNT]` (atomics) ; `applyDefaults` via `kDefaultNorm[]` = source des défauts.
- Valeurs VST3/bridge **normalisées 0..1** ; 0% → 0.0 linéaire (mute dur), 0.8333 = 0 dB, 1.0 = +12 dB.

---

## 5. Mémoire / RAM (442 MB, borderline)

```bash
free -m                                                  # RAM totale/utilisée/libre
ps -o pid,rss -p $(ls -l /proc/*/exe 2>/dev/null | grep -F native-preamp/native-preamp | grep -oE '[0-9]+' | head -1)
dmesg | grep -i 'oom\|killed' | tail -5                  # OOM kills
sync; echo 3 > /proc/sys/vm/drop_caches                  # vider les caches FS
systemctl stop bela_daemon.service                       # arrêter l'IDE web (déjà disable en prod)
```

Le moteur natif est bien plus léger que l'ancien chemin sushi (~280 MB RSS). Garder le BelaDaemon
arrêté en prod (`~/nexus-utils/stop-daemon.sh`) ; `bela_daemon.service` est `systemctl disable`.

---

## 6. Provisioning d'un device neuf

```bash
nexus-utils/provision-bela.sh root@<ip>   # cmdline RT + scripts nexus-utils + rt-tuning + reboot
```

cmdline RT posée : `isolcpus=1-3 irqaffinity=0 nohz_full=1-3 rcu_nocbs=1-3`. Le moteur tient
**44.1 kHz / -p16 (0.33 ms) / 0 underrun**, bridge sur le cœur 0, thread audio sur un cœur isolé.

---

## 7. Workflow typique

### « J'ai modifié le DSP / un param du moteur natif »

```bash
scp -r native-preamp/* root@bela.local:/root/Bela/projects/native-preamp/
ssh root@bela.local 'make -C /root/Bela PROJECT=native-preamp && ~/nexus-utils/start-native.sh'
ssh root@bela.local '~/nexus-utils/status.sh'          # vérifier RUNNING + underrunCount=0
```

### « J'ai modifié la webapp ou le bridge »

```bash
./deploy-webapp.sh                                      # build + deploy + restart bridge (mode natif)
```

### « Le moteur a crashé, qu'est-ce qui s'est passé ? »

```bash
ssh root@bela.local "tail -20 /dev/shm/native-preamp.log"      # erreurs d'init / état
ssh root@bela.local "dmesg | grep -i 'oom\|killed' | tail -3"  # OOM ?
ssh root@bela.local "free -m"                                  # RAM restante
```
