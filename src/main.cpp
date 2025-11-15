/*
 * Décodeur TIC Linky + Upload ThingSpeak v2.0
 * Wemos D1 - Surveillance PAC
 *
 * Améliorations v2:
 * - Persistance locale des données (LittleFS)
 * - 2 tâches séparées: collecte TIC + upload ThingSpeak
 * - Serveur web temps réel avec WebSocket
 * - Configuration dynamique via portail captif (AP mode)
 * - Reset configuration via web ou bouton physique
 */

#include <Arduino.h>
#include <ESP8266WiFi.h>
#include <SoftwareSerial.h>
#include <LittleFS.h>
#include <ESPAsyncWebServer.h>
#include <ESPAsyncTCP.h>
#include <ArduinoJson.h>
#include <DNSServer.h>

// Configuration TIC
#define RX_PIN D7
#define TX_PIN -1
#define BAUD_RATE 9600

// Pins
#define LED_PIN LED_BUILTIN  // LED bleue intégrée (D4/GPIO2)
#define RESET_PIN D6         // Pin reset config (GND au boot = force AP mode)

SoftwareSerial ticSerial(RX_PIN, TX_PIN);

// Serveur Web Asynchrone
AsyncWebServer webServer(80);
AsyncWebSocket ws("/ws");

// Buffer TIC
#define BUFFER_SIZE 256
char buffer[BUFFER_SIZE];
int bufferIndex = 0;

// Caractères de contrôle TIC
#define STX 0x02
#define ETX 0x03
#define LF 0x0A
#define CR 0x0D
#define HT 0x09

bool inFrame = false;

// Structure pour stocker une mesure complète
struct TICData {
  unsigned long timestamp;   // Timestamp de la mesure
  unsigned long easf01;      // Index HP (Wh)
  unsigned long easf02;      // Index HC (Wh)
  int sinsts;                // Puissance instantanée (W)
  int irms1;                 // Courant (A)
  int urms1;                 // Tension (V)
  int smaxsn;                // Puissance max du jour (W)
  int ntarf;                 // Tarif actuel (1=HP, 2=HC)
};

// Données TIC actuelles
TICData currentData = {0};
TICData lastUploadedData = {0};

// Configuration complète (WiFi + ThingSpeak + Intervalles)
struct AppConfig {
  char wifi_ssid[32];
  char wifi_password[64];
  char thingspeak_apikey[20];
  unsigned long collectInterval;  // Intervalle de collecte locale (ms)
  unsigned long uploadInterval;   // Intervalle d'upload ThingSpeak (ms)
};

AppConfig config;  // Configuration chargée depuis LittleFS

// Constantes
const char* thingspeak_server = "api.thingspeak.com";

// Timing
unsigned long lastCollect = 0;
unsigned long lastUpload = 0;
unsigned long lastWiFiAttempt = 0;
const unsigned long WIFI_RETRY_INTERVAL = 300000;  // Tentative reconnexion toutes les 5 min

// File de données locales
#define MAX_LOCAL_RECORDS 5000  // ~41h de données à 30s d'intervalle (~1.7 jours)
#define DATA_FILE "/tic_data.bin"  // Format binaire append-only (32 bytes/record)
#define CONFIG_FILE "/config.json"
#define RECORD_SIZE 32  // Taille fixe d'un enregistrement binaire

// Stats
unsigned int localRecordsCount = 0;
unsigned int totalUploaded = 0;
unsigned int failedUploads = 0;
bool wifiConnected = false;

// Forward declarations
void decodeLigne(char* ligne);
void saveLocalData();
void loadLocalRecordsCount();
void uploadPendingData();
void uploadCurrentData();
bool uploadDataToThingSpeak(TICData data);
bool loadConfig();
void saveConfig();
void startAPMode();
void tryReconnectWiFi();
void resetConfig();
void setupWebServer();
void onWebSocketEvent(AsyncWebSocket *server, AsyncWebSocketClient *client,
                      AwsEventType type, void *arg, uint8_t *data, size_t len);
void sendWebSocketUpdate();
String getHTML();

// ============================================================================
// SETUP
// ============================================================================

void setup() {
  Serial.begin(115200);
  delay(100);

  // Initialisation pins
  pinMode(LED_PIN, OUTPUT);
  digitalWrite(LED_PIN, HIGH);  // Éteinte au démarrage
  pinMode(RESET_PIN, INPUT_PULLUP);

  Serial.println("\n╔════════════════════════════════════╗");
  Serial.println("║  Linky Monitor v2.0                ║");
  Serial.println("║  - Persistance locale (LittleFS)   ║");
  Serial.println("║  - Interface web temps réel        ║");
  Serial.println("║  - Portail captif au 1er boot      ║");
  Serial.println("╚════════════════════════════════════╝\n");

  // Initialisation LittleFS
  if (!LittleFS.begin()) {
    Serial.println("❌ Erreur LittleFS ! Formatage...");
    LittleFS.format();
    if (!LittleFS.begin()) {
      Serial.println("❌ Impossible d'initialiser LittleFS !");
    } else {
      Serial.println("✅ LittleFS formaté et initialisé");
    }
  } else {
    Serial.println("✅ LittleFS initialisé");
    FSInfo fs_info;
    LittleFS.info(fs_info);
    Serial.printf("   Espace total: %d bytes\n", fs_info.totalBytes);
    Serial.printf("   Espace utilisé: %d bytes\n", fs_info.usedBytes);
  }

  // Vérification bouton reset physique (D6 à GND au boot)
  if (digitalRead(RESET_PIN) == LOW) {
    Serial.println("\n🔴 BOUTON RESET DÉTECTÉ - Effacement config");
    LittleFS.remove(CONFIG_FILE);
    delay(2000);  // Temps de relâcher le bouton
  }

  // Chargement de la configuration
  bool configOK = loadConfig();

  // SCÉNARIO 1 : Pas de config → Mode AP bloquant
  if (!configOK) {
    Serial.println("\n⚠️  MODE CONFIGURATION REQUIS");
    startAPMode();  // Bloque ici jusqu'à config + reboot
    return;
  }

  // SCÉNARIO 2 : Config existe → Tentative WiFi NON-BLOQUANTE
  loadLocalRecordsCount();

  Serial.printf("\n📡 Connexion WiFi (%s) - 15s max...", config.wifi_ssid);
  WiFi.mode(WIFI_STA);
  WiFi.begin(config.wifi_ssid, config.wifi_password);

  unsigned long startAttempt = millis();
  while (WiFi.status() != WL_CONNECTED && millis() - startAttempt < 15000) {
    delay(100);
    if (millis() % 500 == 0) Serial.print(".");
  }

  if (WiFi.status() == WL_CONNECTED) {
    wifiConnected = true;
    Serial.println("\n✅ WiFi connecté - Mode complet");
    Serial.print("   IP: ");
    Serial.println(WiFi.localIP());

    setupWebServer();
    Serial.print("   URL: http://");
    Serial.println(WiFi.localIP());
  } else {
    wifiConnected = false;
    Serial.println("\n⚠️  WiFi KO - MODE LOCAL UNIQUEMENT");
    Serial.println("   → Collecte TIC active");
    Serial.println("   → Stockage local actif");
    Serial.println("   → Reconnexion auto toutes les 5 min");
    lastWiFiAttempt = millis();
  }

  // ✅ DÉMARRAGE TIC DANS TOUS LES CAS (mission critique)
  ticSerial.begin(BAUD_RATE, SWSERIAL_7E1);
  Serial.println("✅ TIC démarré");
  Serial.printf("⏱️  Intervalles: Collecte=%ds | Upload=%ds\n",
                config.collectInterval/1000, config.uploadInterval/1000);
  Serial.println("════════════════════════════════════\n");
}

// ============================================================================
// LOOP PRINCIPAL
// ============================================================================

void loop() {
  // ══════════════════════════════════════════════════════════════
  // TÂCHE 1: Lecture continue des trames TIC
  // ══════════════════════════════════════════════════════════════
  if (ticSerial.available()) {
    char c = ticSerial.read();

    if (c == STX) {
      inFrame = true;
      bufferIndex = 0;
      return;
    }

    if (c == ETX) {
      inFrame = false;
      currentData.timestamp = millis();

      // Flash LED pour confirmer acquisition TIC
      digitalWrite(LED_PIN, LOW);   // Allumée
      delay(50);
      digitalWrite(LED_PIN, HIGH);  // Éteinte

      // Envoi temps réel via WebSocket
      sendWebSocketUpdate();
      return;
    }

    if (inFrame) {
      if (c == LF) {
        if (bufferIndex > 0) {
          buffer[bufferIndex] = '\0';
          decodeLigne(buffer);
          bufferIndex = 0;
        }
      }
      else if (c != CR) {
        if (bufferIndex < BUFFER_SIZE - 1) {
          buffer[bufferIndex++] = c;
        }
      }
    }
  }

  // ══════════════════════════════════════════════════════════════
  // TÂCHE 1bis: Stockage local périodique
  // ══════════════════════════════════════════════════════════════
  if (millis() - lastCollect > config.collectInterval) {
    saveLocalData();
    lastCollect = millis();
  }

  // ══════════════════════════════════════════════════════════════
  // TÂCHE 2: Gestion WiFi & Upload ThingSpeak
  // ══════════════════════════════════════════════════════════════

  // SCÉNARIO 3 : WiFi était OK mais perdu → Passe en mode local
  if (wifiConnected && WiFi.status() != WL_CONNECTED) {
    wifiConnected = false;
    Serial.println("\n⚠️  WiFi perdu - Basculement mode local");
    lastWiFiAttempt = millis();
  }

  // SCÉNARIO 4 : WiFi down → Tentative reconnexion toutes les 5 min
  if (!wifiConnected && millis() - lastWiFiAttempt > WIFI_RETRY_INTERVAL) {
    tryReconnectWiFi();
  }

  // Upload ThingSpeak si WiFi OK
  if (millis() - lastUpload > config.uploadInterval) {
    if (wifiConnected) {
      uploadPendingData();
    }
    lastUpload = millis();
  }

  // Cleanup WebSocket
  if (wifiConnected) {
    ws.cleanupClients();
  }
}

// ============================================================================
// DÉCODAGE TIC
// ============================================================================

void decodeLigne(char* ligne) {
  char etiquette[20] = "";
  char donnee[50] = "";

  // Parse la ligne
  int i = 0;
  int idx = 0;

  // Extraction étiquette
  while (ligne[i] != HT && ligne[i] != '\0' && idx < 19) {
    etiquette[idx++] = ligne[i++];
  }
  etiquette[idx] = '\0';

  if (ligne[i] == HT) i++;

  // Skip horodate si présente
  if (ligne[i] == 'H' || ligne[i] == 'E') {
    while (ligne[i] != HT && ligne[i] != '\0') i++;
    if (ligne[i] == HT) i++;
  }

  // Extraction donnée
  idx = 0;
  while (ligne[i] != HT && ligne[i] != '\0' && idx < 49) {
    donnee[idx++] = ligne[i++];
  }
  donnee[idx] = '\0';

  // Stockage des données importantes
  if (strcmp(etiquette, "EASF01") == 0) {
    currentData.easf01 = atol(donnee);
  }
  else if (strcmp(etiquette, "EASF02") == 0) {
    currentData.easf02 = atol(donnee);
  }
  else if (strcmp(etiquette, "SINSTS") == 0) {
    currentData.sinsts = atoi(donnee);
  }
  else if (strcmp(etiquette, "IRMS1") == 0) {
    currentData.irms1 = atoi(donnee);
  }
  else if (strcmp(etiquette, "URMS1") == 0) {
    currentData.urms1 = atoi(donnee);
  }
  else if (strcmp(etiquette, "SMAXSN") == 0) {
    currentData.smaxsn = atoi(donnee);
  }
  else if (strcmp(etiquette, "NTARF") == 0) {
    currentData.ntarf = atoi(donnee);
  }
}

// ============================================================================
// PERSISTANCE LOCALE (LittleFS) - Format binaire append-only
// ============================================================================

void saveLocalData() {
  if (localRecordsCount >= MAX_LOCAL_RECORDS) {
    Serial.println("⚠️  Buffer local plein ! Suppression des anciennes données...");
    LittleFS.remove(DATA_FILE);
    localRecordsCount = 0;
  }

  // Append mode : écriture binaire directe de la structure (32 bytes)
  File file = LittleFS.open(DATA_FILE, "a");  // 'a' = append
  if (file) {
    // Écriture binaire directe de la structure TICData
    file.write((uint8_t*)&currentData, sizeof(TICData));
    file.close();
    localRecordsCount++;
    Serial.printf("💾 Donnée sauvegardée localement (%d en attente, ~%d KB)\n",
                  localRecordsCount, (localRecordsCount * sizeof(TICData)) / 1024);
  } else {
    Serial.println("❌ Erreur sauvegarde locale");
  }
}

void loadLocalRecordsCount() {
  File file = LittleFS.open(DATA_FILE, "r");
  if (!file) {
    localRecordsCount = 0;
    return;
  }

  // Calcul du nombre de records = taille fichier / taille record
  size_t fileSize = file.size();
  file.close();

  localRecordsCount = fileSize / sizeof(TICData);

  if (localRecordsCount > 0) {
    Serial.printf("📊 %d enregistrement(s) local(aux) en attente (~%d KB)\n",
                  localRecordsCount, fileSize / 1024);
  }
}

// ============================================================================
// UPLOAD THINGSPEAK
// ============================================================================

void uploadPendingData() {
  if (localRecordsCount == 0) {
    // Pas de données en attente, upload des données actuelles
    uploadCurrentData();
    return;
  }

  // Upload des données stockées localement
  Serial.printf("\n📤 Upload des %d données en attente...\n", localRecordsCount);

  File file = LittleFS.open(DATA_FILE, "r");
  if (!file) {
    Serial.println("❌ Impossible d'ouvrir le fichier de données");
    return;
  }

  // Lecture du premier enregistrement binaire (32 bytes)
  TICData data;
  size_t bytesRead = file.read((uint8_t*)&data, sizeof(TICData));

  if (bytesRead != sizeof(TICData)) {
    Serial.println("❌ Erreur lecture enregistrement");
    file.close();
    return;
  }

  // Upload du premier enregistrement
  if (uploadDataToThingSpeak(data)) {
    // Suppression du premier enregistrement : copie des suivants dans un fichier temporaire
    File tempFile = LittleFS.open("/tic_data.tmp", "w");
    if (tempFile) {
      // Copier tous les enregistrements sauf le premier
      uint8_t buffer[sizeof(TICData)];
      while (file.available() >= sizeof(TICData)) {
        file.read(buffer, sizeof(TICData));
        tempFile.write(buffer, sizeof(TICData));
      }
      tempFile.close();
      file.close();

      // Remplacer le fichier original par le temporaire
      LittleFS.remove(DATA_FILE);
      LittleFS.rename("/tic_data.tmp", DATA_FILE);

      localRecordsCount--;
      Serial.printf("✅ Upload OK - Reste %d enregistrement(s)\n", localRecordsCount);
    } else {
      Serial.println("❌ Erreur création fichier temporaire");
      file.close();
    }
  } else {
    failedUploads++;
    Serial.println("❌ Échec upload - Réessai au prochain cycle");
    file.close();
  }
}

void uploadCurrentData() {
  if (uploadDataToThingSpeak(currentData)) {
    lastUploadedData = currentData;
    totalUploaded++;
  } else {
    failedUploads++;
  }
}

bool uploadDataToThingSpeak(TICData data) {
  Serial.println("📡 Upload vers ThingSpeak...");

  WiFiClient client;

  if (!client.connect(thingspeak_server, 80)) {
    Serial.println("❌ Erreur connexion ThingSpeak");
    return false;
  }

  // Calcul de la consommation depuis le dernier envoi
  unsigned long consoDepuisEnvoi = 0;
  if (lastUploadedData.easf01 > 0) {
    consoDepuisEnvoi = (data.easf01 - lastUploadedData.easf01) +
                       (data.easf02 - lastUploadedData.easf02);
  }

  // Construction de l'URL
  String url = "/update?api_key=";
  url += config.thingspeak_apikey;
  url += "&field1=" + String(data.sinsts);                    // Puissance instantanée
  url += "&field2=" + String(data.easf01 / 1000.0, 1);       // Index HP en kWh
  url += "&field3=" + String(data.easf02 / 1000.0, 1);       // Index HC en kWh
  url += "&field4=" + String(data.irms1);                     // Courant
  url += "&field5=" + String(data.urms1);                     // Tension
  url += "&field6=" + String(data.smaxsn);                    // Puissance max jour
  url += "&field7=" + String(data.ntarf);                     // Tarif
  url += "&field8=" + String(consoDepuisEnvoi);              // Conso depuis dernier envoi

  // Envoi de la requête
  client.print(String("GET ") + url + " HTTP/1.1\r\n" +
               "Host: " + thingspeak_server + "\r\n" +
               "Connection: close\r\n\r\n");

  delay(500);

  bool success = false;

  // Lecture de la réponse
  while(client.available()) {
    String line = client.readStringUntil('\r');
    if (line.length() > 0 && line.length() < 10) {
      Serial.print("   Réponse: ");
      Serial.println(line);
      if (line.toInt() > 0) {
        success = true;
      }
    }
  }

  client.stop();

  // Double flash LED pour confirmer upload ThingSpeak
  if (success) {
    for (int i = 0; i < 2; i++) {
      digitalWrite(LED_PIN, LOW);   // Allumée
      delay(100);
      digitalWrite(LED_PIN, HIGH);  // Éteinte
      delay(100);
    }
  }

  return success;
}

// ============================================================================
// CONFIGURATION & WIFIMANAGER
// ============================================================================

bool loadConfig() {
  File file = LittleFS.open(CONFIG_FILE, "r");
  if (!file) {
    Serial.println("⚠️  Pas de fichier de configuration");
    return false;
  }

  StaticJsonDocument<512> doc;
  DeserializationError error = deserializeJson(doc, file);
  file.close();

  if (error) {
    Serial.println("❌ Erreur lecture configuration");
    return false;
  }

  // Chargement config WiFi + ThingSpeak + Intervalles
  strlcpy(config.wifi_ssid, doc["wifi_ssid"] | "", sizeof(config.wifi_ssid));
  strlcpy(config.wifi_password, doc["wifi_password"] | "", sizeof(config.wifi_password));
  strlcpy(config.thingspeak_apikey, doc["thingspeak_apikey"] | "", sizeof(config.thingspeak_apikey));
  config.collectInterval = doc["collectInterval"] | 30000;
  config.uploadInterval = doc["uploadInterval"] | 30000;

  // Vérification que les champs essentiels sont remplis
  if (strlen(config.wifi_ssid) == 0 || strlen(config.thingspeak_apikey) == 0) {
    Serial.println("❌ Configuration incomplète");
    return false;
  }

  Serial.println("✅ Configuration chargée");
  Serial.printf("   WiFi SSID: %s\n", config.wifi_ssid);
  Serial.printf("   ThingSpeak API: %s\n", config.thingspeak_apikey);
  return true;
}

void saveConfig() {
  StaticJsonDocument<512> doc;
  doc["wifi_ssid"] = config.wifi_ssid;
  doc["wifi_password"] = config.wifi_password;
  doc["thingspeak_apikey"] = config.thingspeak_apikey;
  doc["collectInterval"] = config.collectInterval;
  doc["uploadInterval"] = config.uploadInterval;

  File file = LittleFS.open(CONFIG_FILE, "w");
  if (file) {
    serializeJson(doc, file);
    file.close();
    Serial.println("✅ Configuration sauvegardée");
  } else {
    Serial.println("❌ Erreur sauvegarde configuration");
  }
}

void startAPMode() {
  Serial.println("\n╔════════════════════════════════════╗");
  Serial.println("║  MODE CONFIGURATION (AP)           ║");
  Serial.println("╚════════════════════════════════════╝");
  Serial.println("1. Connectez-vous au WiFi: LinkyMonitor_SETUP");
  Serial.println("2. Ouvrez http://192.168.4.1 dans votre navigateur");
  Serial.println("3. Configurez WiFi + ThingSpeak API Key");
  Serial.println("4. Le module redémarrera automatiquement\n");

  // Démarre le point d'accès
  WiFi.mode(WIFI_AP);
  WiFi.softAP("LinkyMonitor_SETUP");

  IPAddress apIP(192, 168, 4, 1);
  WiFi.softAPConfig(apIP, apIP, IPAddress(255, 255, 255, 0));

  Serial.print("📡 AP démarré - IP: ");
  Serial.println(WiFi.softAPIP());

  // DNS captif (redirige toutes les requêtes vers notre serveur)
  DNSServer dnsServer;
  dnsServer.start(53, "*", apIP);

  // Serveur web pour la configuration
  AsyncWebServer apServer(80);
  bool configReceived = false;

  // Page de configuration
  apServer.on("/", HTTP_GET, [](AsyncWebServerRequest *request){
    String html = R"rawliteral(
<!DOCTYPE html>
<html lang="fr">
<head>
    <meta charset="UTF-8">
    <meta name="viewport" content="width=device-width, initial-scale=1.0">
    <title>Configuration Linky Monitor</title>
    <style>
        * { margin: 0; padding: 0; box-sizing: border-box; }
        body {
            font-family: Arial, sans-serif;
            background: linear-gradient(135deg, #667eea 0%, #764ba2 100%);
            min-height: 100vh;
            display: flex;
            align-items: center;
            justify-content: center;
            padding: 20px;
        }
        .container {
            background: white;
            border-radius: 15px;
            padding: 30px;
            max-width: 500px;
            width: 100%;
            box-shadow: 0 10px 30px rgba(0,0,0,0.3);
        }
        h1 {
            color: #667eea;
            margin-bottom: 10px;
            font-size: 24px;
        }
        .subtitle {
            color: #666;
            margin-bottom: 30px;
            font-size: 14px;
        }
        .form-group {
            margin-bottom: 20px;
        }
        label {
            display: block;
            margin-bottom: 5px;
            color: #333;
            font-weight: bold;
            font-size: 14px;
        }
        input {
            width: 100%;
            padding: 12px;
            border: 2px solid #ddd;
            border-radius: 8px;
            font-size: 14px;
            transition: border-color 0.3s;
        }
        input:focus {
            outline: none;
            border-color: #667eea;
        }
        .btn {
            width: 100%;
            padding: 15px;
            background: #667eea;
            color: white;
            border: none;
            border-radius: 8px;
            font-size: 16px;
            font-weight: bold;
            cursor: pointer;
            transition: background 0.3s;
        }
        .btn:hover {
            background: #5568d3;
        }
        .info {
            background: #e3f2fd;
            padding: 15px;
            border-radius: 8px;
            margin-bottom: 20px;
            font-size: 13px;
            color: #1976d2;
        }
    </style>
</head>
<body>
    <div class="container">
        <h1>⚡ Linky Monitor v2.0</h1>
        <p class="subtitle">Configuration initiale</p>

        <div class="info">
            ℹ️ Configurez votre réseau WiFi et votre clé API ThingSpeak pour démarrer la surveillance.
        </div>

        <form id="configForm">
            <div class="form-group">
                <label>SSID WiFi</label>
                <input type="text" name="ssid" id="ssid" required placeholder="Nom de votre réseau WiFi">
            </div>

            <div class="form-group">
                <label>Mot de passe WiFi</label>
                <input type="password" name="password" id="password" required placeholder="Mot de passe WiFi">
            </div>

            <div class="form-group">
                <label>Clé API ThingSpeak</label>
                <input type="text" name="apikey" id="apikey" required maxlength="20" placeholder="Votre Write API Key">
            </div>

            <div class="form-group">
                <label>Intervalle de collecte (secondes)</label>
                <input type="number" name="collect" id="collect" value="30" min="15" max="600">
            </div>

            <div class="form-group">
                <label>Intervalle d'upload (secondes)</label>
                <input type="number" name="upload" id="upload" value="30" min="15" max="600">
            </div>

            <button type="submit" class="btn">💾 Enregistrer et redémarrer</button>
        </form>
    </div>

    <script>
        document.getElementById('configForm').onsubmit = function(e) {
            e.preventDefault();

            var formData = new FormData(this);
            var data = {};
            formData.forEach((value, key) => data[key] = value);

            fetch('/save', {
                method: 'POST',
                headers: {'Content-Type': 'application/json'},
                body: JSON.stringify(data)
            })
            .then(res => res.json())
            .then(data => {
                if (data.status === 'ok') {
                    alert('✅ Configuration enregistrée !\n\nLe module va redémarrer.\nReconnectez-vous à votre réseau WiFi habituel.');
                } else {
                    alert('❌ Erreur : ' + data.message);
                }
            })
            .catch(err => {
                alert('❌ Erreur de communication');
            });
        };
    </script>
</body>
</html>
)rawliteral";
    request->send(200, "text/html", html);
  });

  // Endpoint de sauvegarde
  apServer.on("/save", HTTP_POST, [&configReceived](AsyncWebServerRequest *request){}, NULL,
    [&configReceived](AsyncWebServerRequest *request, uint8_t *data, size_t len, size_t index, size_t total){
      StaticJsonDocument<512> doc;
      DeserializationError error = deserializeJson(doc, data, len);

      if (error) {
        request->send(400, "application/json", "{\"status\":\"error\",\"message\":\"JSON invalide\"}");
        return;
      }

      // Récupération et validation
      const char* ssid = doc["ssid"];
      const char* password = doc["password"];
      const char* apikey = doc["apikey"];
      int collect = doc["collect"] | 30;
      int upload = doc["upload"] | 30;

      if (!ssid || !password || !apikey || strlen(ssid) == 0 || strlen(apikey) == 0) {
        request->send(400, "application/json", "{\"status\":\"error\",\"message\":\"Champs manquants\"}");
        return;
      }

      // Sauvegarde de la configuration
      strlcpy(config.wifi_ssid, ssid, sizeof(config.wifi_ssid));
      strlcpy(config.wifi_password, password, sizeof(config.wifi_password));
      strlcpy(config.thingspeak_apikey, apikey, sizeof(config.thingspeak_apikey));
      config.collectInterval = collect * 1000;
      config.uploadInterval = upload * 1000;

      // Validation des intervalles
      if (config.collectInterval < 15000) config.collectInterval = 30000;
      if (config.uploadInterval < 15000) config.uploadInterval = 30000;

      saveConfig();

      request->send(200, "application/json", "{\"status\":\"ok\"}");

      configReceived = true;
      Serial.println("✅ Configuration reçue et sauvegardée");
    });

  apServer.begin();
  Serial.println("✅ Serveur de configuration démarré");

  // Boucle d'attente de la configuration (timeout 5 minutes)
  unsigned long startTime = millis();
  while (!configReceived && millis() - startTime < 300000) {
    dnsServer.processNextRequest();
    delay(10);
  }

  if (!configReceived) {
    Serial.println("❌ Timeout - Aucune configuration reçue");
    delay(2000);
    ESP.restart();
  }

  Serial.println("✅ Redémarrage...");
  delay(2000);
  ESP.restart();
}

void tryReconnectWiFi() {
  if (strlen(config.wifi_ssid) == 0) {
    Serial.println("⚠️  Pas de SSID configuré");
    return;
  }

  Serial.printf("🔄 Tentative reconnexion WiFi (%s)...", config.wifi_ssid);
  WiFi.begin(config.wifi_ssid, config.wifi_password);

  unsigned long startAttempt = millis();
  while (WiFi.status() != WL_CONNECTED && millis() - startAttempt < 10000) {
    delay(100);
  }

  if (WiFi.status() == WL_CONNECTED) {
    wifiConnected = true;
    Serial.println(" ✅ Reconnecté !");
    Serial.print("   IP: ");
    Serial.println(WiFi.localIP());
    setupWebServer();
  } else {
    Serial.println(" ❌ Échec");
    lastWiFiAttempt = millis();
  }
}

void resetConfig() {
  Serial.println("🔄 Effacement configuration...");
  LittleFS.remove(CONFIG_FILE);
  LittleFS.remove(DATA_FILE);  // Optionnel: efface aussi les données locales
  Serial.println("✅ Configuration effacée - Redémarrage...");
  delay(2000);
  ESP.restart();
}

// ============================================================================
// SERVEUR WEB & WEBSOCKET
// ============================================================================

void setupWebServer() {
  // WebSocket handler
  ws.onEvent(onWebSocketEvent);
  webServer.addHandler(&ws);

  // Page principale
  webServer.on("/", HTTP_GET, [](AsyncWebServerRequest *request){
    request->send(200, "text/html", getHTML());
  });

  // API: Configuration
  webServer.on("/api/config", HTTP_GET, [](AsyncWebServerRequest *request){
    StaticJsonDocument<256> doc;
    doc["collectInterval"] = config.collectInterval;
    doc["uploadInterval"] = config.uploadInterval;
    doc["localRecords"] = localRecordsCount;
    doc["totalUploaded"] = totalUploaded;
    doc["failedUploads"] = failedUploads;
    doc["wifiConnected"] = wifiConnected;

    String response;
    serializeJson(doc, response);
    request->send(200, "application/json", response);
  });

  // API: Mise à jour config
  webServer.on("/api/config", HTTP_POST, [](AsyncWebServerRequest *request){}, NULL,
    [](AsyncWebServerRequest *request, uint8_t *data, size_t len, size_t index, size_t total){
      StaticJsonDocument<256> doc;
      DeserializationError error = deserializeJson(doc, data);

      if (!error) {
        if (doc.containsKey("collectInterval")) {
          config.collectInterval = doc["collectInterval"];
        }
        if (doc.containsKey("uploadInterval")) {
          config.uploadInterval = doc["uploadInterval"];
        }
        saveConfig();
        request->send(200, "application/json", "{\"status\":\"ok\"}");
      } else {
        request->send(400, "application/json", "{\"status\":\"error\"}");
      }
    });

  // API: Données actuelles
  webServer.on("/api/current", HTTP_GET, [](AsyncWebServerRequest *request){
    StaticJsonDocument<512> doc;
    doc["timestamp"] = currentData.timestamp;
    doc["sinsts"] = currentData.sinsts;
    doc["irms1"] = currentData.irms1;
    doc["urms1"] = currentData.urms1;
    doc["easf01"] = currentData.easf01;
    doc["easf02"] = currentData.easf02;
    doc["smaxsn"] = currentData.smaxsn;
    doc["ntarf"] = currentData.ntarf;

    String response;
    serializeJson(doc, response);
    request->send(200, "application/json", response);
  });

  // API: Reset configuration (efface config + reboot)
  webServer.on("/api/reset", HTTP_POST, [](AsyncWebServerRequest *request){
    request->send(200, "application/json", "{\"status\":\"resetting\"}");
    delay(500);
    resetConfig();  // Efface config et redémarre
  });

  webServer.begin();
}

void onWebSocketEvent(AsyncWebSocket *server, AsyncWebSocketClient *client,
                      AwsEventType type, void *arg, uint8_t *data, size_t len) {
  if (type == WS_EVT_CONNECT) {
    Serial.printf("WebSocket client #%u connected\n", client->id());
    // Envoi immédiat des données actuelles
    sendWebSocketUpdate();
  } else if (type == WS_EVT_DISCONNECT) {
    Serial.printf("WebSocket client #%u disconnected\n", client->id());
  }
}

void sendWebSocketUpdate() {
  if (ws.count() == 0) return;

  StaticJsonDocument<512> doc;
  doc["ts"] = currentData.timestamp;
  doc["p"] = currentData.sinsts;
  doc["i"] = currentData.irms1;
  doc["u"] = currentData.urms1;
  doc["hp"] = currentData.easf01;
  doc["hc"] = currentData.easf02;
  doc["pmax"] = currentData.smaxsn;
  doc["tarif"] = currentData.ntarf;
  doc["tarif_str"] = (currentData.ntarf == 1) ? "HP" : "HC";

  String response;
  serializeJson(doc, response);
  ws.textAll(response);
}

// ============================================================================
// INTERFACE WEB HTML
// ============================================================================

String getHTML() {
  return R"rawliteral(
<!DOCTYPE html>
<html lang="fr">
<head>
    <meta charset="UTF-8">
    <meta name="viewport" content="width=device-width, initial-scale=1.0">
    <title>Linky Monitor v2.0</title>
    <style>
        * { margin: 0; padding: 0; box-sizing: border-box; }
        body {
            font-family: 'Segoe UI', Tahoma, Geneva, Verdana, sans-serif;
            background: linear-gradient(135deg, #667eea 0%, #764ba2 100%);
            min-height: 100vh;
            padding: 20px;
        }
        .container {
            max-width: 1200px;
            margin: 0 auto;
        }
        header {
            background: white;
            border-radius: 10px;
            padding: 20px;
            margin-bottom: 20px;
            box-shadow: 0 4px 6px rgba(0,0,0,0.1);
        }
        h1 {
            color: #667eea;
            font-size: 28px;
            margin-bottom: 5px;
        }
        .subtitle {
            color: #888;
            font-size: 14px;
        }
        .status {
            display: inline-block;
            padding: 5px 10px;
            border-radius: 20px;
            font-size: 12px;
            font-weight: bold;
            margin-left: 10px;
        }
        .status.online { background: #10b981; color: white; }
        .status.offline { background: #ef4444; color: white; }

        .grid {
            display: grid;
            grid-template-columns: repeat(auto-fit, minmax(250px, 1fr));
            gap: 20px;
            margin-bottom: 20px;
        }
        .card {
            background: white;
            border-radius: 10px;
            padding: 20px;
            box-shadow: 0 4px 6px rgba(0,0,0,0.1);
        }
        .card h2 {
            font-size: 14px;
            color: #888;
            margin-bottom: 10px;
            text-transform: uppercase;
        }
        .card .value {
            font-size: 36px;
            font-weight: bold;
            color: #333;
        }
        .card .unit {
            font-size: 18px;
            color: #888;
            margin-left: 5px;
        }
        .card.power .value { color: #f59e0b; }
        .card.current .value { color: #3b82f6; }
        .card.voltage .value { color: #8b5cf6; }
        .card.tarif .value { color: #10b981; }

        .config-section {
            background: white;
            border-radius: 10px;
            padding: 20px;
            box-shadow: 0 4px 6px rgba(0,0,0,0.1);
            margin-bottom: 20px;
        }
        .config-section h2 {
            color: #667eea;
            margin-bottom: 15px;
        }
        .form-group {
            margin-bottom: 15px;
        }
        .form-group label {
            display: block;
            margin-bottom: 5px;
            color: #555;
            font-weight: 500;
        }
        .form-group input {
            width: 100%;
            padding: 10px;
            border: 2px solid #e5e7eb;
            border-radius: 5px;
            font-size: 14px;
        }
        .btn {
            background: #667eea;
            color: white;
            border: none;
            padding: 10px 20px;
            border-radius: 5px;
            cursor: pointer;
            font-size: 14px;
            font-weight: bold;
        }
        .btn:hover {
            background: #5568d3;
        }

        .stats {
            display: flex;
            justify-content: space-around;
            margin-top: 15px;
        }
        .stat {
            text-align: center;
        }
        .stat .label {
            font-size: 12px;
            color: #888;
        }
        .stat .num {
            font-size: 24px;
            font-weight: bold;
            color: #667eea;
        }

        @media (max-width: 768px) {
            .grid {
                grid-template-columns: 1fr;
            }
        }
    </style>
</head>
<body>
    <div class="container">
        <header>
            <h1>⚡ Linky Monitor v2.0
                <span class="status" id="wsStatus">OFFLINE</span>
            </h1>
            <div class="subtitle">Surveillance en temps réel de votre consommation électrique</div>
        </header>

        <div class="grid">
            <div class="card power">
                <h2>Puissance Instantanée</h2>
                <div>
                    <span class="value" id="power">---</span>
                    <span class="unit">W</span>
                </div>
            </div>

            <div class="card current">
                <h2>Courant</h2>
                <div>
                    <span class="value" id="current">---</span>
                    <span class="unit">A</span>
                </div>
            </div>

            <div class="card voltage">
                <h2>Tension</h2>
                <div>
                    <span class="value" id="voltage">---</span>
                    <span class="unit">V</span>
                </div>
            </div>

            <div class="card tarif">
                <h2>Tarif Actuel</h2>
                <div>
                    <span class="value" id="tarif">---</span>
                </div>
            </div>
        </div>

        <div class="card">
            <h2>Index</h2>
            <div class="stats">
                <div class="stat">
                    <div class="label">Heures Pleines</div>
                    <div class="num" id="hp">---</div>
                    <div class="label">kWh</div>
                </div>
                <div class="stat">
                    <div class="label">Heures Creuses</div>
                    <div class="num" id="hc">---</div>
                    <div class="label">kWh</div>
                </div>
                <div class="stat">
                    <div class="label">Max Journée</div>
                    <div class="num" id="pmax">---</div>
                    <div class="label">W</div>
                </div>
            </div>
        </div>

        <div class="config-section">
            <h2>⚙️ Configuration</h2>
            <div class="form-group">
                <label>Intervalle de collecte locale (secondes)</label>
                <input type="number" id="collectInterval" min="15" max="600" step="5" value="30">
            </div>
            <div class="form-group">
                <label>Intervalle d'upload ThingSpeak (secondes)</label>
                <input type="number" id="uploadInterval" min="15" max="600" step="5" value="30">
            </div>
            <button class="btn" onclick="saveConfig()">💾 Sauvegarder</button>
            <button class="btn" style="background:#ef4444; margin-left:10px;" onclick="resetConfig()">🔄 Reset Configuration</button>

            <div class="stats">
                <div class="stat">
                    <div class="label">En attente locale</div>
                    <div class="num" id="localRecords">0</div>
                </div>
                <div class="stat">
                    <div class="label">Total uploadé</div>
                    <div class="num" id="totalUploaded">0</div>
                </div>
                <div class="stat">
                    <div class="label">Échecs</div>
                    <div class="num" id="failedUploads">0</div>
                </div>
            </div>
        </div>
    </div>

    <script>
        let ws;

        function connectWebSocket() {
            ws = new WebSocket('ws://' + window.location.hostname + '/ws');

            ws.onopen = function() {
                document.getElementById('wsStatus').textContent = 'ONLINE';
                document.getElementById('wsStatus').className = 'status online';
                console.log('WebSocket connecté');
            };

            ws.onclose = function() {
                document.getElementById('wsStatus').textContent = 'OFFLINE';
                document.getElementById('wsStatus').className = 'status offline';
                console.log('WebSocket déconnecté - Reconnexion dans 5s...');
                setTimeout(connectWebSocket, 5000);
            };

            ws.onmessage = function(event) {
                const data = JSON.parse(event.data);
                updateDisplay(data);
            };
        }

        function updateDisplay(data) {
            document.getElementById('power').textContent = data.p || '---';
            document.getElementById('current').textContent = data.i || '---';
            document.getElementById('voltage').textContent = data.u || '---';
            document.getElementById('tarif').textContent = data.tarif_str || '---';
            document.getElementById('hp').textContent = (data.hp / 1000).toFixed(1);
            document.getElementById('hc').textContent = (data.hc / 1000).toFixed(1);
            document.getElementById('pmax').textContent = data.pmax || '---';
        }

        function loadConfig() {
            fetch('/api/config')
                .then(res => res.json())
                .then(data => {
                    document.getElementById('collectInterval').value = data.collectInterval / 1000;
                    document.getElementById('uploadInterval').value = data.uploadInterval / 1000;
                    document.getElementById('localRecords').textContent = data.localRecords;
                    document.getElementById('totalUploaded').textContent = data.totalUploaded;
                    document.getElementById('failedUploads').textContent = data.failedUploads;
                });
        }

        function saveConfig() {
            const config = {
                collectInterval: parseInt(document.getElementById('collectInterval').value) * 1000,
                uploadInterval: parseInt(document.getElementById('uploadInterval').value) * 1000
            };

            fetch('/api/config', {
                method: 'POST',
                headers: { 'Content-Type': 'application/json' },
                body: JSON.stringify(config)
            })
            .then(res => res.json())
            .then(data => {
                if (data.status === 'ok') {
                    alert('✅ Configuration sauvegardée !');
                    loadConfig();
                }
            });
        }

        function resetConfig() {
            if (!confirm('⚠️ ATTENTION !\n\nCette action va:\n- Effacer la configuration WiFi\n- Effacer la clé API ThingSpeak\n- Effacer les données locales\n- Redémarrer en mode AP\n\nÊtes-vous sûr ?')) {
                return;
            }

            fetch('/api/reset', {
                method: 'POST'
            })
            .then(res => res.json())
            .then(data => {
                alert('🔄 Redémarrage en cours...\n\nReconnectez-vous au WiFi "LinkyMonitor_SETUP" pour reconfigurer.');
            })
            .catch(err => {
                // Normal, le module redémarre
                alert('🔄 Module redémarré en mode configuration');
            });
        }

        // Initialisation
        connectWebSocket();
        loadConfig();
        setInterval(loadConfig, 10000); // Refresh stats toutes les 10s
    </script>
</body>
</html>
)rawliteral";
}
