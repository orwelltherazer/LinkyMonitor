# Linky Monitor v2.0 - Guide d'utilisation

## Nouvelles fonctionnalités

### 1. Persistance locale des données
- ✅ Stockage automatique des données sur la mémoire flash (LittleFS)
- ✅ Conservation des données même en cas de coupure WiFi
- ✅ Upload automatique dès que le WiFi revient
- ✅ Buffer de **5000 enregistrements** maximum (~41h à 30s d'intervalle)
- ✅ **Format binaire optimisé** (32 bytes/record vs 80 bytes JSON)

### 2. Interface web temps réel
- ✅ Serveur web embarqué accessible via l'IP de l'ESP8266
- ✅ Mise à jour en temps réel via WebSocket
- ✅ Affichage de toutes les métriques : puissance, courant, tension, index, tarif
- ✅ Design responsive (ordinateur, tablette, mobile)

### 3. Configuration dynamique
- ✅ **Portail captif au premier démarrage** (mode AP)
- ✅ Configuration WiFi + ThingSpeak via interface web
- ✅ Modification des intervalles via l'interface web
- ✅ Intervalle de collecte locale configurable
- ✅ Intervalle d'upload ThingSpeak configurable
- ✅ Sauvegarde persistante de la configuration
- ✅ **Reset configuration** (via web ou bouton physique D6)

### 4. Indicateurs visuels
- ✅ **1 flash LED** à chaque acquisition TIC réussie
- ✅ **2 flashs LED** à chaque upload ThingSpeak réussi

## Installation

### 1. Prérequis PlatformIO

Le fichier `platformio.ini` a été mis à jour pour ESP8266. Assurez-vous d'avoir PlatformIO installé.

### 2. Installation des dépendances

Les bibliothèques suivantes seront installées automatiquement :
- `ESP8266WiFi` - Gestion WiFi
- `ESPAsyncWebServer` - Serveur web asynchrone
- `ESPAsyncTCP` - Communication TCP asynchrone
- `ArduinoJson` (version 6.x) - Gestion JSON

### 3. Compilation et upload

```bash
cd c:\Projets\LinkyMonitor
pio run -t upload
pio device monitor -b 115200
```

## Configuration initiale

### Mode portail captif (au premier démarrage)

Au premier démarrage (ou après un reset de configuration), le module démarre automatiquement en **mode AP** :

1. **Connectez-vous au WiFi** : `LinkyMonitor_SETUP`
2. **Ouvrez votre navigateur** à l'adresse `http://192.168.4.1`
3. **Remplissez le formulaire** :
   - SSID WiFi
   - Mot de passe WiFi
   - Clé API ThingSpeak (Write API Key)
   - Intervalle de collecte (défaut : 30 secondes)
   - Intervalle d'upload (défaut : 30 secondes)
4. **Cliquez sur "Enregistrer et redémarrer"**

Le module redémarre et se connecte automatiquement à votre réseau WiFi.

### Reset de configuration

Trois méthodes pour réinitialiser la configuration :

1. **Bouton physique** : Connecter la pin D6 à GND au démarrage
2. **Via l'interface web** : Bouton "Reset Configuration"
3. **Via l'API** : `POST /api/reset`

## Utilisation

### 1. Premier démarrage

Au démarrage, le moniteur série (115200 bauds) affichera :

```
╔════════════════════════════════════╗
║  Linky Monitor v2.0                ║
║  - Persistance locale (LittleFS)   ║
║  - Interface web temps réel        ║
╚════════════════════════════════════╝

✅ LittleFS initialisé
   Espace total: 2072576 bytes
   Espace utilisé: 1024 bytes
ℹ️  Configuration par défaut
✅ Configuration sauvegardée
📊 0 enregistrement(s) local(aux) en attente

📡 Connexion WiFi...........
✅ WiFi connecté !
   IP: 192.168.1.100
✅ Serveur web démarré
   URL: http://192.168.1.100
✅ En écoute des trames TIC...

⏱️  Intervalles: Collecte=10s | Upload=30s
════════════════════════════════════
```

### 2. Accès à l'interface web

Ouvrez un navigateur et accédez à l'adresse IP affichée (ex: `http://192.168.1.100`)

Vous verrez :
- 📊 **Puissance instantanée** - Mise à jour en temps réel
- ⚡ **Courant** - En ampères
- 🔌 **Tension** - En volts
- 💰 **Tarif actuel** - HP ou HC
- 📈 **Index HP/HC** - En kWh
- ⚙️ **Configuration** - Modifier les intervalles

### 3. Fonctionnement en mode déconnecté

Si le WiFi est coupé :
- ✅ Les données TIC continuent d'être collectées
- ✅ Stockage local toutes les 10 secondes (par défaut)
- ✅ Message dans le moniteur série : `⚠️  WiFi perdu - Stockage local uniquement`
- ✅ Buffer jusqu'à 100 enregistrements

Quand le WiFi revient :
- ✅ Reconnexion automatique
- ✅ Upload des données stockées (une par une)
- ✅ Message : `📤 Upload des X données en attente...`

## Architecture du code

### Tâche 1 : Collecte TIC (continue)
```cpp
loop() {
  // Lecture des trames TIC en continu
  if (ticSerial.available()) {
    // Décodage ligne par ligne
    decodeLigne(buffer);
    // Envoi WebSocket pour affichage temps réel
    sendWebSocketUpdate();
  }

  // Stockage local périodique
  if (millis() - lastCollect > config.collectInterval) {
    saveLocalData();  // Sauvegarde dans LittleFS
  }
}
```

### Tâche 2 : Upload ThingSpeak (périodique)
```cpp
loop() {
  if (millis() - lastUpload > config.uploadInterval) {
    if (WiFi.status() == WL_CONNECTED) {
      // Upload des données en attente OU données actuelles
      uploadPendingData();
    }
  }
}
```

### Stockage LittleFS

**Format binaire** (`/tic_data.bin`) :
- Fichier append-only (ajout séquentiel)
- Chaque enregistrement = 32 bytes fixes
- Structure TICData :
  ```cpp
  struct TICData {
    unsigned long timestamp;   // 4 bytes
    unsigned long easf01;      // 4 bytes (HP index)
    unsigned long easf02;      // 4 bytes (HC index)
    int sinsts;                // 4 bytes (power)
    int irms1;                 // 4 bytes (current)
    int urms1;                 // 4 bytes (voltage)
    int smaxsn;                // 4 bytes (max power)
    int ntarf;                 // 4 bytes (tariff)
  };  // Total: 32 bytes
  ```
- **Avantage** : 60% plus compact que JSON, pas de parsing nécessaire
- **Capacité** : 5000 records × 32 bytes = 160 KB (~41h à 30s)

**Configuration** (`/config.json`) :
```json
{
  "wifi_ssid": "VotreSSID",
  "wifi_password": "VotreMotDePasse",
  "thingspeak_apikey": "VOTRE_API_KEY",
  "collectInterval": 30000,
  "uploadInterval": 30000
}
```

## API REST

L'interface web expose une API REST :

### GET `/api/current`
Retourne les données TIC actuelles

```json
{
  "timestamp": 123456789,
  "sinsts": 2500,
  "irms1": 11,
  "urms1": 230,
  "easf01": 12345678,
  "easf02": 9876543,
  "smaxsn": 3200,
  "ntarf": 1
}
```

### GET `/api/config`
Retourne la configuration et les statistiques

```json
{
  "collectInterval": 10000,
  "uploadInterval": 30000,
  "localRecords": 5,
  "totalUploaded": 142,
  "failedUploads": 2,
  "wifiConnected": true
}
```

### POST `/api/config`
Mise à jour de la configuration

```json
{
  "collectInterval": 15000,
  "uploadInterval": 60000
}
```

## WebSocket

Endpoint : `ws://<IP>/ws`

Messages envoyés automatiquement à chaque nouvelle trame TIC :

```json
{
  "ts": 123456789,
  "p": 2500,
  "i": 11,
  "u": 230,
  "hp": 12345678,
  "hc": 9876543,
  "pmax": 3200,
  "tarif": 1,
  "tarif_str": "HP"
}
```

## Indicateurs LED

- 💡 **1 flash court (50ms)** à chaque acquisition TIC réussie
- 💡 **2 flashs courts (100ms)** à chaque upload ThingSpeak réussi
- 💡 **LED éteinte** en temps normal

## Moniteur Série

Messages importants :
- `💾 Donnée sauvegardée localement (X en attente, ~X KB)` - Sauvegarde LittleFS
- `📤 Upload des X données en attente...` - Upload du buffer
- `✅ Upload OK - Reste X enregistrement(s)` - Succès
- `❌ Échec upload - Réessai au prochain cycle` - Erreur temporaire
- `⚠️  Buffer local plein !` - Maximum atteint (5000 records, ~160 KB)
- `⚠️  WiFi perdu - Basculement mode local` - Détection perte WiFi
- `🔄 Tentative reconnexion WiFi...` - Reconnexion auto toutes les 5 min

## Optimisations possibles

### Court terme
- [ ] Upload par batch (plusieurs enregistrements à la fois) pour accélérer la vidange du buffer
- [ ] Graphiques historiques dans l'interface web
- [ ] Export CSV des données locales via interface web

### Long terme
- [ ] Support MQTT en alternative à ThingSpeak
- [ ] Alertes de consommation (SMS, email, push)
- [ ] Mode deep sleep pour économie d'énergie
- [ ] OTA (Over-The-Air) updates pour mise à jour firmware sans câble

## Comparaison v1 vs v2

| Fonctionnalité | v1 | v2 |
|----------------|----|----|
| Lecture TIC | ✅ | ✅ |
| Upload ThingSpeak | ✅ | ✅ |
| Persistance locale | ❌ | ✅ (5000 records, binaire) |
| Résistance coupure WiFi | ❌ | ✅ (reconnexion auto 5 min) |
| Interface web | ❌ | ✅ (temps réel WebSocket) |
| Configuration WiFi | Code dur | ✅ Portail captif |
| Configuration ThingSpeak | Code dur | ✅ Via interface web |
| Configuration dynamique | ❌ | ✅ (intervalles ajustables) |
| API REST | ❌ | ✅ |
| Statistiques | ❌ | ✅ |
| Reset configuration | ❌ | ✅ (web + bouton D6) |
| Indicateurs LED | ❌ | ✅ (1 flash TIC, 2 upload) |

## Dépannage

### Le serveur web ne démarre pas
- Vérifiez que le WiFi est connecté
- Vérifiez l'IP dans le moniteur série
- Essayez de redémarrer l'ESP8266

### Les données ne sont pas sauvegardées
- Vérifiez l'espace disponible : `LittleFS.info(fs_info)`
- Si le buffer est plein, les anciennes données sont effacées automatiquement

### Upload ThingSpeak échoue
- Vérifiez votre API Key
- ThingSpeak limite à 1 requête toutes les 15 secondes
- Vérifiez votre connexion Internet

### WebSocket se déconnecte
- Normal, la reconnexion est automatique toutes les 5 secondes
- Vérifiez la stabilité de votre réseau local

## Support

Pour toute question ou problème :
1. Vérifiez le moniteur série (115200 bauds)
2. Consultez les logs dans l'interface web (F12 → Console)
3. Vérifiez les paramètres de configuration

---

**Version** : 2.0
**Date** : Novembre 2024
**Compatibilité** : ESP8266 (Wemos D1 Mini)
