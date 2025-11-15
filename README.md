# ⚡ Linky Monitor v2.0

**Système de monitoring intelligent pour compteurs Linky français**

Collecte automatique des données de consommation électrique via le protocole TIC (Télé-Information Client) avec upload vers ThingSpeak, interface web temps réel, et persistance locale des données.

---

## 📋 Table des matières

- [Fonctionnalités](#-fonctionnalités)
- [Matériel requis](#-matériel-requis)
- [Installation](#-installation)
- [Premier démarrage](#-premier-démarrage)
- [Utilisation](#-utilisation)
- [Interface web](#-interface-web)
- [Scénarios d'utilisation](#-scénarios-dutilisation)
- [Architecture technique](#-architecture-technique)
- [API REST](#-api-rest)
- [Indicateurs LED](#-indicateurs-led)
- [Dépannage](#-dépannage)
- [FAQ](#-faq)

---

## ✨ Fonctionnalités

### 🎯 Fonctionnalités principales

- ✅ **Lecture TIC en temps réel** : Protocole standard Linky (9600 bauds, 7E1)
- ✅ **Upload ThingSpeak** : Envoi automatique vers le cloud (configurable)
- ✅ **Persistance locale** : Stockage binaire jusqu'à 5000 enregistrements (~41h à 30s)
- ✅ **Interface web** : Dashboard temps réel avec WebSocket
- ✅ **Configuration WiFi** : Portail captif WiFiManager au premier boot
- ✅ **Résilience WiFi** : Continue la collecte même sans WiFi, reconnexion automatique
- ✅ **Reset configuration** : Via bouton web ou pin physique

### 📊 Données collectées

| Étiquette TIC | Description | ThingSpeak Field |
|---------------|-------------|------------------|
| `SINSTS` | Puissance instantanée (W) | Field 1 |
| `EASF01` | Index Heures Pleines (kWh) | Field 2 |
| `EASF02` | Index Heures Creuses (kWh) | Field 3 |
| `IRMS1` | Courant (A) | Field 4 |
| `URMS1` | Tension (V) | Field 5 |
| `SMAXSN` | Puissance max journée (W) | Field 6 |
| `NTARF` | Tarif actuel (1=HP, 2=HC) | Field 7 |
| - | Consommation depuis dernier envoi (Wh) | Field 8 |

### 🔄 Gestion intelligente du WiFi

```
┌─────────────────────────────────────────────────┐
│  WiFi OK    → Mode complet (collecte + upload) │
│  WiFi DOWN  → Mode local (collecte uniquement) │
│               → Stockage binaire (5000 records) │
│               → Reconnexion auto toutes les 5min│
│  WiFi BACK  → Upload automatique du buffer     │
└─────────────────────────────────────────────────┘
```

**Garantie : La collecte TIC n'est JAMAIS interrompue !**

---

## 🛠️ Matériel requis

### Matériel principal

| Composant | Modèle | Quantité | Notes |
|-----------|--------|----------|-------|
| Microcontrôleur | **Wemos D1 Mini** (ESP8266) | 1 | 4MB Flash minimum |
| Compteur | **Linky** (mode TIC standard) | 1 | Tous modèles compatibles |
| Câble TIC | Câble 2 fils (I1/I2) | 1 | Connecteur borniers Linky |

### Connexions

```
Linky (Borniers TIC)          Wemos D1 Mini
┌─────────────┐              ┌──────────────┐
│  I1 (TIC+)  │──────────────│ D7 (GPIO13)  │
│  I2 (TIC-)  │──────────────│ GND          │
└─────────────┘              └──────────────┘

Optionnel : Bouton Reset
┌──────────┐
│ Bouton   │──────────────│ D6 (GPIO12)  │
│          │──────────────│ GND          │
└──────────┘              └──────────────┘
```

### Schéma de câblage

```
         Linky TIC                  Wemos D1 Mini
         ┌─────┐
    I1 ──┤  •  ├──────────────────── D7 (RX)
    I2 ──┤  •  ├──────────────────── GND
         └─────┘
                                     D6 ────┬─── Bouton Reset
                                            │
                                           GND
```

> ⚠️ **Important** : Le Linky TIC fournit un signal série inversé. Utilisez D7 en SoftwareSerial avec polarité correcte.

---

## 📦 Installation

### 1. Prérequis logiciels

- **PlatformIO** : [Installation](https://platformio.org/install)
- **Git** (optionnel)

### 2. Clonage du projet

```bash
git clone https://github.com/votre-repo/LinkyMonitor.git
cd LinkyMonitor
```

Ou téléchargez et extrayez le ZIP du projet.

### 3. Compilation

```bash
# Installation automatique des dépendances
pio run

# Compilation + Upload
pio run -t upload

# Monitoring série (115200 bauds)
pio device monitor -b 115200
```

### 4. Dépendances automatiques

Les bibliothèques suivantes sont installées automatiquement par PlatformIO :

- `ESP8266WiFi` - Gestion WiFi
- `ESPAsyncWebServer` - Serveur web asynchrone
- `ESPAsyncTCP` - TCP asynchrone
- `ArduinoJson` v6.21.3 - Gestion JSON
- `WiFiManager` v2.0.16-rc.2 - Configuration WiFi

---

## 🚀 Premier démarrage

### Étape 1 : Flash du firmware

```bash
pio run -t upload
```

### Étape 2 : Configuration initiale

Au premier boot, le module démarre en **mode AP** (Access Point) :

```
╔════════════════════════════════════╗
║  MODE CONFIGURATION (AP)           ║
╚════════════════════════════════════╝
1. Connectez-vous au WiFi: LinkyMonitor_SETUP
2. Le portail captif devrait s'ouvrir automatiquement
3. Configurez WiFi + ThingSpeak API Key
4. Le module redémarrera automatiquement
```

**Actions à faire :**

1. **Connectez-vous au WiFi** : `LinkyMonitor_SETUP` (pas de mot de passe)
2. **Portail captif** : S'ouvre automatiquement (sinon allez sur `192.168.4.1`)
3. **Remplissez le formulaire** :
   - SSID WiFi de votre box
   - Mot de passe WiFi
   - **ThingSpeak API Key** (obligatoire)
   - Intervalle collecte (défaut: 30s)
   - Intervalle upload (défaut: 30s)
4. **Cliquez sur "Save"** → Le module redémarre

### Étape 3 : Vérification

Ouvrez le moniteur série (`pio device monitor -b 115200`) :

```
✅ Configuration chargée
   WiFi SSID: Livebox-XXXX
   ThingSpeak API: ABC123XYZ

📡 Connexion WiFi (Livebox-XXXX) - 15s max...
✅ WiFi connecté - Mode complet
   IP: 192.168.1.100
   URL: http://192.168.1.100
✅ TIC démarré
⏱️  Intervalles: Collecte=30s | Upload=30s
```

🎉 **C'est prêt !** Accédez à l'interface web via l'IP affichée.

---

## 💻 Utilisation

### Interface web

Accédez à l'IP du module (ex: `http://192.168.1.100`)

**Dashboard en temps réel :**

![Interface web](docs/interface-preview.png)

#### Sections de l'interface

1. **📊 Tuiles de données** (mise à jour en temps réel)
   - Puissance instantanée (W)
   - Courant (A)
   - Tension (V)
   - Tarif actuel (HP/HC)

2. **📈 Index de consommation**
   - Heures Pleines (kWh)
   - Heures Creuses (kWh)
   - Maximum journée (W)

3. **⚙️ Configuration**
   - Modification des intervalles
   - Statistiques (données en attente, uploadées, échecs)
   - **Bouton Reset** (rouge)

#### Status WebSocket

- 🟢 **ONLINE** : Connexion temps réel active
- 🔴 **OFFLINE** : WebSocket déconnecté (reconnexion auto dans 5s)

---

## 🔧 Scénarios d'utilisation

### Scénario 1 : Fonctionnement normal

```
Boot → Config OK → WiFi OK → Mode complet
├─ Collecte TIC continue
├─ Sauvegarde locale toutes les 30s
├─ Upload ThingSpeak toutes les 30s
└─ Interface web accessible
```

**LED :**
- Flash rapide toutes les ~2s (acquisition TIC)
- Double flash toutes les 30s (upload ThingSpeak)

### Scénario 2 : Coupure WiFi

```
WiFi down détecté
├─ Basculement mode LOCAL
├─ Collecte TIC continue ✅
├─ Sauvegarde locale continue ✅
├─ Tentative reconnexion toutes les 5 min
└─ Buffer : jusqu'à 5000 records (~41h)
```

**Moniteur série :**
```
⚠️  WiFi perdu - Basculement mode local
💾 Donnée sauvegardée localement (142 en attente, ~4 KB)
🔄 Tentative reconnexion WiFi (Livebox-XXXX)... ❌ Échec
```

### Scénario 3 : Reconnexion WiFi

```
WiFi de retour
├─ Reconnexion automatique
├─ Upload du buffer (1 par 1)
└─ Retour mode normal
```

**Moniteur série :**
```
🔄 Tentative reconnexion WiFi (Livebox-XXXX)... ✅ Reconnecté !
   IP: 192.168.1.100
📤 Upload des 142 données en attente...
📡 Upload vers ThingSpeak...
✅ Upload OK - Reste 141 enregistrement(s)
...
✅ Upload OK - Reste 0 enregistrement(s)
```

### Scénario 4 : Mauvais mot de passe WiFi

```
Boot → Config OK → WiFi ÉCHEC (15s)
├─ Basculement mode LOCAL
├─ Collecte TIC active
├─ Stockage local actif
└─ Tentatives reconnexion toutes les 5 min
```

**Solution :**
- **Option A** : Attendez que le WiFi revienne (reconnexion auto)
- **Option B** : Pin D6 → GND au boot → Force AP mode → Reconfigurez

### Scénario 5 : Reset configuration

#### Via interface web (WiFi OK)

```
Interface web → Bouton "Reset Configuration"
→ Confirmation
→ Effacement config + données locales
→ Reboot en mode AP
```

#### Via bouton physique (D6 → GND)

```
Pin D6 à GND au boot
→ Effacement config
→ Mode AP forcé
```

**Moniteur série :**
```
🔴 BOUTON RESET DÉTECTÉ - Effacement config

╔════════════════════════════════════╗
║  MODE CONFIGURATION (AP)           ║
╚════════════════════════════════════╝
1. Connectez-vous au WiFi: LinkyMonitor_SETUP
...
```

---

## 🏗️ Architecture technique

### Stack logiciel

```
┌─────────────────────────────────────────┐
│  Interface Web (HTML/CSS/JS)            │
│  - WebSocket temps réel                 │
│  - Bootstrap-like responsive design     │
└─────────────────────────────────────────┘
           ↕ WebSocket / REST API
┌─────────────────────────────────────────┐
│  ESPAsyncWebServer + WebSocket          │
│  - Routes HTTP                          │
│  - API REST (/api/config, /api/reset)   │
└─────────────────────────────────────────┘
           ↕
┌─────────────────────────────────────────┐
│  Logique métier (main.cpp)              │
│  - Tâche 1: Collecte TIC                │
│  - Tâche 2: Upload ThingSpeak           │
│  - Gestion WiFi intelligente            │
└─────────────────────────────────────────┘
     ↕                    ↕
┌──────────────┐   ┌──────────────────────┐
│  LittleFS    │   │  ThingSpeak Cloud    │
│  - Config    │   │  - 8 champs          │
│  - Buffer    │   │  - Historique        │
└──────────────┘   └──────────────────────┘
     ↕
┌──────────────────────────────────────────┐
│  SoftwareSerial (D7) → Linky TIC         │
│  - 9600 bauds, 7E1                       │
│  - STX/ETX framing                       │
└──────────────────────────────────────────┘
```

### Stockage des données

#### Format binaire optimisé

```c
struct TICData {
  unsigned long timestamp;   // 4 bytes
  unsigned long easf01;      // 4 bytes
  unsigned long easf02;      // 4 bytes
  int sinsts;                // 4 bytes
  int irms1;                 // 4 bytes
  int urms1;                 // 4 bytes
  int smaxsn;                // 4 bytes
  int ntarf;                 // 4 bytes
};
// Total : 32 bytes / record
```

**Avantages :**
- ✅ Compact : 32 bytes vs 80 bytes (JSON)
- ✅ Rapide : Pas de parsing, lecture/écriture directe
- ✅ Économe en RAM : < 1 KB vs 400 KB (JSON complet)

#### Fichiers LittleFS

| Fichier | Type | Taille max | Description |
|---------|------|------------|-------------|
| `/config.json` | JSON | ~500 bytes | WiFi, ThingSpeak, intervalles |
| `/tic_data.bin` | Binaire | ~160 KB | Buffer 5000 records |
| `/tic_data.tmp` | Binaire | ~160 KB | Fichier temporaire (upload) |

### Timing & Intervalles

```
Événement                    Intervalle par défaut
─────────────────────────────────────────────────
Collecte TIC                 Continu (asynchrone)
Sauvegarde locale           30s (configurable 15-600s)
Upload ThingSpeak           30s (configurable 15-600s)
Reconnexion WiFi            5 min (si déconnecté)
Refresh stats interface     10s (automatique)
```

---

## 🔌 API REST

### Endpoints disponibles

#### GET `/api/config`

Récupère la configuration et les statistiques.

**Réponse :**
```json
{
  "collectInterval": 30000,
  "uploadInterval": 30000,
  "localRecords": 142,
  "totalUploaded": 5834,
  "failedUploads": 3,
  "wifiConnected": true
}
```

#### POST `/api/config`

Modifie les intervalles de collecte et d'upload.

**Body :**
```json
{
  "collectInterval": 60000,
  "uploadInterval": 120000
}
```

**Réponse :**
```json
{
  "status": "ok"
}
```

#### GET `/api/current`

Récupère les données TIC actuelles.

**Réponse :**
```json
{
  "timestamp": 123456789,
  "sinsts": 2450,
  "irms1": 11,
  "urms1": 230,
  "easf01": 12345678,
  "easf02": 9876543,
  "smaxsn": 3200,
  "ntarf": 1
}
```

#### POST `/api/reset`

Efface la configuration et redémarre en mode AP.

**Réponse :**
```json
{
  "status": "resetting"
}
```

> ⚠️ Le module redémarre immédiatement après cette commande.

### WebSocket

**Endpoint :** `ws://<IP>/ws`

**Messages reçus (temps réel) :**
```json
{
  "ts": 123456789,
  "p": 2450,
  "i": 11,
  "u": 230,
  "hp": 12345678,
  "hc": 9876543,
  "pmax": 3200,
  "tarif": 1,
  "tarif_str": "HP"
}
```

**Fréquence :** À chaque trame TIC reçue (~2s)

---

## 💡 Indicateurs LED

La LED bleue intégrée (GPIO2 / D4) fournit un feedback visuel :

| Pattern | Signification | Fréquence |
|---------|---------------|-----------|
| 🔵 Flash court (50ms) | Acquisition TIC réussie | ~2-3s |
| 🔵🔵 Double flash (200ms) | Upload ThingSpeak OK | 30s (configurable) |
| 🔴 LED allumée fixe | Erreur critique | Rare |

**Exemple de séquence normale :**
```
🔵 ─────── 🔵 ─────── 🔵 ─────── 🔵🔵 ─────── 🔵 ───────
TIC    TIC    TIC    TIC+Upload    TIC
```

---

## 🛠️ Dépannage

### Problème : Le portail captif ne s'ouvre pas

**Solutions :**
1. Ouvrez manuellement `http://192.168.4.1` dans votre navigateur
2. Désactivez les données mobiles sur votre smartphone
3. Oubliez le réseau WiFi et reconnectez-vous

### Problème : WiFi ne se connecte pas

**Vérifications :**
```bash
# Moniteur série
pio device monitor -b 115200

# Cherchez cette ligne
📡 Connexion WiFi (VotreSSID) - 15s max...
```

**Causes possibles :**
- ❌ Mauvais mot de passe → Bouton reset (D6→GND) → Reconfigurez
- ❌ WiFi 5GHz → Utilisez WiFi 2.4GHz uniquement (ESP8266 limitation)
- ❌ SSID caché → Le WiFiManager ne détecte pas les SSID cachés

### Problème : Pas de données TIC

**Vérifications :**
1. **Câblage** : I1 sur D7, I2 sur GND
2. **Activation TIC sur Linky** :
   - Appuyez sur `+` pendant 3s
   - Naviguez jusqu'à "Mode TIC"
   - Activez "Mode Standard" (pas historique)
3. **Moniteur série** : Vous devriez voir des trames TIC

```
--- Données reçues ---
Puissance: 2450 W
Courant: 11 A
Tension: 230 V
Index HP: 12345.6 kWh
Index HC: 9876.5 kWh
Tarif: HP
```

### Problème : Upload ThingSpeak échoue

**Vérifications :**
1. **API Key valide** : Vérifiez sur ThingSpeak.com
2. **Limite ThingSpeak** : Maximum 1 requête toutes les 15 secondes
3. **Connexion Internet** : Testez `ping api.thingspeak.com`

**Moniteur série :**
```
📡 Upload vers ThingSpeak...
❌ Erreur connexion ThingSpeak
```

**Solution :**
- Vérifiez votre connexion Internet
- Vérifiez l'API Key (interface web → Reset → Reconfigurez)

### Problème : Buffer local plein

```
⚠️  Buffer local plein ! Suppression des anciennes données...
```

**Causes :**
- WiFi down pendant > 41h
- ThingSpeak inaccessible pendant longtemps

**Solution :**
- Le système efface automatiquement le buffer
- Pas de perte de données : le buffer redémarre à zéro
- Rétablissez la connexion WiFi dès que possible

### Problème : Interface web inaccessible

**Vérifications :**
1. **WiFi connecté ?**
   ```
   ✅ WiFi connecté - Mode complet
      IP: 192.168.1.100
   ```
2. **Même réseau ?** Votre PC/smartphone doit être sur le même WiFi
3. **Firewall ?** Désactivez temporairement

**Solution de secours :**
- Reset (D6→GND) → Mode AP → Interface à `192.168.4.1`

---

## ❓ FAQ

### Combien de temps de données peut-on stocker localement ?

**Réponse :** Jusqu'à **5000 enregistrements**.

Avec l'intervalle par défaut (30s) :
- 5000 × 30s = **150 000 secondes** = **41.6 heures** = **~1.7 jours**

Espace utilisé : ~160 KB (sur 2-3 MB disponibles)

### Que se passe-t-il si le buffer est plein ?

Le système **efface automatiquement** le buffer et recommence à zéro. Aucune intervention nécessaire.

### Peut-on changer les intervalles après configuration ?

**Oui !** Via l'interface web :
1. Section "Configuration"
2. Modifiez les intervalles
3. Cliquez sur "Sauvegarder"
4. Effet immédiat, pas besoin de rebooter

### Le système consomme beaucoup de RAM ?

**Non.** Grâce au stockage binaire append-only :
- RAM utilisée : < 1 KB
- Pas de chargement complet en mémoire
- Parfait pour ESP8266 (80 KB RAM total)

### Peut-on utiliser sans ThingSpeak ?

**Non**, ThingSpeak API Key est obligatoire actuellement.

**Alternative :** Modifiez le code pour envoyer vers votre propre serveur (MQTT, InfluxDB, etc.)

### Comment faire une sauvegarde de la configuration ?

La configuration est dans `/config.json` sur LittleFS.

**Via code :**
```cpp
// Lecture
File file = LittleFS.open("/config.json", "r");
String config = file.readString();
file.close();
Serial.println(config);
```

**Sauvegarde manuelle :**
1. Notez SSID, mot de passe, API Key
2. En cas de reset, reconfigurez avec ces valeurs

### Le module fonctionne-t-il avec Linky triphasé ?

**Oui**, mais seules les données de la phase 1 sont collectées par défaut.

Pour triphasé complet, modifiez `decodeLigne()` pour parser `IRMS2`, `IRMS3`, `URMS2`, `URMS3`.

### Compatibilité avec mode TIC historique ?

**Non**, le code actuel supporte uniquement le **mode TIC standard**.

Le mode historique utilise un format différent (1200 bauds, 7E1).

---

## 📚 Ressources

### Documentation officielle

- [Spécification TIC Enedis](https://www.enedis.fr/media/2035/download)
- [ThingSpeak API](https://www.mathworks.com/help/thingspeak/)
- [ESP8266 Arduino Core](https://arduino-esp8266.readthedocs.io/)
- [WiFiManager](https://github.com/tzapu/WiFiManager)

### Outils utiles

- [PlatformIO](https://platformio.org/)
- [ThingSpeak](https://thingspeak.com/)
- [Arduino IDE](https://www.arduino.cc/en/software) (alternative)

---

## 📄 Licence

**MIT License**

Copyright (c) 2024 LinkyMonitor

Permission is hereby granted, free of charge, to any person obtaining a copy of this software and associated documentation files (the "Software"), to deal in the Software without restriction, including without limitation the rights to use, copy, modify, merge, publish, distribute, sublicense, and/or sell copies of the Software, and to permit persons to whom the Software is furnished to do so, subject to the following conditions:

The above copyright notice and this permission notice shall be included in all copies or substantial portions of the Software.

THE SOFTWARE IS PROVIDED "AS IS", WITHOUT WARRANTY OF ANY KIND, EXPRESS OR IMPLIED.

---

## 🤝 Contributions

Les contributions sont les bienvenues !

1. Fork le projet
2. Créez une branche (`git checkout -b feature/amelioration`)
3. Committez (`git commit -m 'Ajout fonctionnalité X'`)
4. Push (`git push origin feature/amelioration`)
5. Ouvrez une Pull Request

---

## 📞 Support

- **Issues GitHub** : [Ouvrir un ticket](https://github.com/votre-repo/LinkyMonitor/issues)
- **Discussions** : [Forum](https://github.com/votre-repo/LinkyMonitor/discussions)

---

**Fait avec ❤️ par la communauté DIY Home Automation**

Version: 2.0 | Dernière mise à jour: 2024
