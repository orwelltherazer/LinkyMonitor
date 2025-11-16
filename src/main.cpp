/*
 * Décodeur TIC Linky + Upload v2.0
 * Wemos D1 - Surveillance PAC
 *
 * Améliorations v2:
 * - Persistance locale des données (LittleFS)
 * - 2 tâches séparées: collecte TIC + upload 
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
#include <time.h>
#include <WiFiClientSecure.h>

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
  unsigned long timestamp;   // Timestamp Unix de la mesure (horodate TIC)
  bool hasValidTimestamp;    // Flag indiquant si le timestamp est valide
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

// Variables pour le parsing de l'horodate TIC
char currentHorodate[13] = "";  // "AAMMJJHHMMSS" + null terminator
bool horodateDisponible = false;

// Variables pour le snapshot et la sauvegarde
bool trameComplete = false;  // Flag indiquant qu'une trame TIC complète est reçue
unsigned long lastSnapshotTime = 0;  // Dernier moment où un snapshot a été sauvegardé

// Configuration complète (WiFi + API Personnalisée + Intervalles)
struct AppConfig {
  char wifi_ssid[32];
  char wifi_password[64];
  char api_url[100];          // URL de votre API personnalisée
  char api_key[50];           // Clé API de votre service
  unsigned long collectInterval;  // Intervalle de collecte locale (ms)
  unsigned long uploadInterval;   // Intervalle d'upload (ms)
};

AppConfig config;  // Configuration chargée depuis LittleFS



// Timing
unsigned long lastCollect = 0;
unsigned long lastUpload = 0;
unsigned long lastWiFiAttempt = 0;
const unsigned long WIFI_RETRY_INTERVAL = 300000;  // Tentative reconnexion toutes les 5 min

// File de données locales
#define MAX_LOCAL_RECORDS 5000  // ~41h de données à 30s d'intervalle (~1.7 jours)
#define DATA_FILE "/tic_data.bin"  // Format binaire append-only (33 bytes/record avec flag timestamp)
#define CONFIG_FILE "/config.json"
#define RECORD_SIZE sizeof(TICData)  // Taille fixe d'un enregistrement binaire

// Stats
unsigned int localRecordsCount = 0;
unsigned int totalUploaded = 0;
unsigned int failedUploads = 0;
bool wifiConnected = false;
bool ticDataReceived = false;  // Flag indiquant qu'au moins une trame TIC valide a été reçue

// Structure pour stocker les messages de l'API
struct ApiMessage {
  unsigned long timestamp;
  char message[100]; // Message de l'API
};

#define MAX_API_MESSAGES 3
ApiMessage lastApiMessages[MAX_API_MESSAGES];
int apiMessageIndex = 0; // Index du prochain message à écrire

// Forward declarations
void decodeLigne(char* ligne);
void saveLocalData();
void loadLocalRecordsCount();
void uploadPendingData();
void uploadCurrentData();
bool uploadDataToCustomAPI(TICData data);
bool loadConfig();
void saveConfig();
void startAPMode();
void tryReconnectWiFi();
void resetConfig();
void setupWebServer();
void onWebSocketEvent(AsyncWebSocket *server, AsyncWebSocketClient *client,
                      AwsEventType type, void *arg, uint8_t *data, size_t len);
void sendWebSocketUpdate();
unsigned long convertHorodateToUnix(const char* horodate);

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
  Serial.printf("⏱️  Intervalles: Collecte=%lds | Upload=%lds\n",
                config.collectInterval/1000, config.uploadInterval/1000);
  Serial.println("════════════════════════════════════\n");
}

// ============================================================================
// LOOP PRINCIPAL
// ============================================================================

void loop() {
  // ══════════════════════════════════════════════════════════════
  // TÂCHE 1: Lecture continue des trames TIC (avec délai pour debug)
  // ══════════════════════════════════════════════════════════════
  if (ticSerial.available()) {
    char c = ticSerial.read();
    
    // DÉLAI ARTIFICIEL POUR DEBUG (à commenter en production)
    // delay(100);  // 100ms entre chaque caractère pour ralentir la lecture

    if (c == STX) {
      inFrame = true;
      bufferIndex = 0;
      return;
    }

    if (c == ETX) {
      inFrame = false;
      
      // Marquer la trame comme complète si on a un timestamp valide
      if (currentData.hasValidTimestamp && ticDataReceived) {
        trameComplete = true;
      }

      // Flash LED pour confirmer acquisition TIC
      // digitalWrite(LED_PIN, LOW);   // Allumée
      // delay(50);
      // digitalWrite(LED_PIN, HIGH);  // Éteinte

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
  // TÂCHE 1bis: Stockage local par snapshot de trame complète
  // ══════════════════════════════════════════════════════════════
  if (trameComplete && (millis() - lastSnapshotTime > config.collectInterval)) {
    saveLocalData();
    lastSnapshotTime = millis();
    trameComplete = false;  // Réinitialiser le flag
  }

  // ══════════════════════════════════════════════════════════════
  // TÂCHE 2: Gestion WiFi & Upload 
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

  // Upload si WiFi OK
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
// CONVERSION HORODATE TIC → TIMESTAMP UNIX
// ============================================================================

unsigned long convertHorodateToUnix(const char* horodate) {
  // Format: "AAMMJJHHMMSS" (12 caractères)
  // Exemple: "241125112045" → 24/11/25 11:20:45
  
  if (strlen(horodate) != 12) return 0;
  
  // Extraction manuelle des chiffres pour éviter les problèmes avec atoi
  int aa = (horodate[0] - '0') * 10 + (horodate[1] - '0');  // Année (2 chiffres)
  int mm = (horodate[2] - '0') * 10 + (horodate[3] - '0');  // Mois
  int jj = (horodate[4] - '0') * 10 + (horodate[5] - '0');  // Jour
  int hh = (horodate[6] - '0') * 10 + (horodate[7] - '0');  // Heure
  int mn = (horodate[8] - '0') * 10 + (horodate[9] - '0');  // Minute
  int ss = (horodate[10] - '0') * 10 + (horodate[11] - '0'); // Seconde
  
  // Conversion en année complète (2000-2099)
  int annee = 2000 + aa;
  
  // Validation basique
  if (mm < 1 || mm > 12 || jj < 1 || jj > 31 || 
      hh > 23 || mn > 59 || ss > 59) {
    return 0;
  }
  
  // Calcul manuel du timestamp Unix pour éviter les problèmes de fuseau
  // Epoch: 01/01/1970 00:00:00 UTC
  
  // Jours par mois (non bissextile pour simplifier)
  const int joursParMois[] = {31,28,31,30,31,30,31,31,30,31,30,31};
  
  // Calcul des jours depuis 1970
  unsigned long jours = 0;
  
  // Jours des années complètes
  for (int y = 1970; y < annee; y++) {
    jours += 365;
    if ((y % 4 == 0 && y % 100 != 0) || (y % 400 == 0)) {
      jours += 1; // Année bissextile
    }
  }
  
  // Jours des mois complets de l'année en cours
  for (int m = 1; m < mm; m++) {
    jours += joursParMois[m-1];
    if (m == 2 && ((annee % 4 == 0 && annee % 100 != 0) || (annee % 400 == 0))) {
      jours += 1; // Février bissextile
    }
  }
  
  // Jours du mois en cours (jj-1 car on commence à 1)
  jours += (jj - 1);
  
  // Conversion en secondes
  unsigned long timestamp = jours * 86400;  // Jours → secondes
  timestamp += hh * 3600;               // Heures → secondes
  timestamp += mn * 60;                 // Minutes → secondes
  timestamp += ss;                       // Secondes
  
  return timestamp;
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

  // Pas d'horodate à extraire ici - on utilise le champ DATE

  // Extraction donnée
  idx = 0;
  while (ligne[i] != HT && ligne[i] != '\0' && idx < 49) {
    donnee[idx++] = ligne[i++];
  }
  donnee[idx] = '\0';

  // Stockage des données importantes
  if (strcmp(etiquette, "DATE") == 0) {
    // Le champ DATE peut contenir un préfixe 'H' ou 'E' + 12 caractères
    char* horodatePtr = donnee;
    if ((donnee[0] == 'H' || donnee[0] == 'E') && strlen(donnee) == 13) {
      horodatePtr = donnee + 1;  // Skip le préfixe H/E
    }
    
    // Extraction de l'horodate du champ DATE (format: AAMMJJHHMMSS)
    if (strlen(horodatePtr) == 12) {
      strncpy(currentHorodate, horodatePtr, 12);
      currentHorodate[12] = '\0';
      horodateDisponible = true;
      
      // Convertir en timestamp Unix et stocker dans currentData
      unsigned long ts = convertHorodateToUnix(currentHorodate);
      if (ts > 0) {
        currentData.timestamp = ts;
        currentData.hasValidTimestamp = true;
      } else {
        Serial.printf("❌ Erreur conversion horodate: %s\n", currentHorodate);
      }
    } else {
      Serial.printf("❌ Format DATE incorrect: '%s' (longueur: %d, attendu 12)\n", horodatePtr, strlen(horodatePtr));
    }
  }
  else if (strcmp(etiquette, "EASF01") == 0) {
    currentData.easf01 = atol(donnee);
    ticDataReceived = true;  // On a reçu des données TIC valides
  }
  else if (strcmp(etiquette, "EASF02") == 0) {
    currentData.easf02 = atol(donnee);
    ticDataReceived = true;
  }
  else if (strcmp(etiquette, "SINSTS") == 0) {
    currentData.sinsts = atoi(donnee);
    ticDataReceived = true;
  }
  else if (strcmp(etiquette, "IRMS1") == 0) {
    currentData.irms1 = atoi(donnee);
    ticDataReceived = true;
  }
  else if (strcmp(etiquette, "URMS1") == 0) {
    currentData.urms1 = atoi(donnee);
    ticDataReceived = true;
  }
  else if (strcmp(etiquette, "SMAXSN") == 0) {
    // SMAXSN format: "HAAAMMJJHHMMSS   VALEUR   X"
    // On cherche la valeur numérique après l'horodate
    int valeur = 0;
    bool enValeur = false;
    
    for (int i = 0; i < (int)strlen(donnee); i++) {
      if (donnee[i] >= '0' && donnee[i] <= '9') {
        if (!enValeur && i > 12) {  // Skip l'horodate (12+ chars)
          enValeur = true;
        }
        if (enValeur) {
          valeur = valeur * 10 + (donnee[i] - '0');
        }
      } else {
        if (enValeur) {
          break;  // Fin de la valeur numérique
        }
      }
    }
    
    currentData.smaxsn = valeur;
    ticDataReceived = true;
  }
  else if (strcmp(etiquette, "NTARF") == 0) {
    currentData.ntarf = atoi(donnee);
    ticDataReceived = true;
  }
}

// ============================================================================
// PERSISTANCE LOCALE (LittleFS) - Format binaire append-only
// ============================================================================

void saveLocalData() {
  // Ne sauvegarder que si on a un timestamp TIC valide
  if (!currentData.hasValidTimestamp) {
    Serial.println("⚠️  Pas d'horodate TIC valide - Sauvegarde ignorée");
    return;
  }

  if (localRecordsCount >= MAX_LOCAL_RECORDS) {
    Serial.println("⚠️  Buffer local plein ! Suppression des anciennes données...");
    LittleFS.remove(DATA_FILE);
    localRecordsCount = 0;
  }

  // Append mode : écriture binaire directe de la structure (33 bytes avec le flag)
  File file = LittleFS.open(DATA_FILE, "a");  // 'a' = append
  if (file) {
    // Écriture binaire directe de la structure TICData
    file.write((uint8_t*)&currentData, sizeof(TICData));
    file.close();
    localRecordsCount++;
    Serial.printf("💾 [DEBUG] Ecriture locale: %dW | HP:%.1fkWh | HC:%.1fkWh | %s\n",
                  currentData.sinsts, 
                  currentData.easf01 / 1000.0, 
                  currentData.easf02 / 1000.0,
                  currentData.hasValidTimestamp ? "TS OK" : "TS NOK");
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
// UPLOAD DATA
// ============================================================================

void uploadPendingData() {
  Serial.println("📤 [DEBUG] Tentative d'upload des données...");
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
  if (uploadDataToCustomAPI(data)) {
    // Suppression du premier enregistrement : copie des suivants dans un fichier temporaire
    File tempFile = LittleFS.open("/tic_data.tmp", "w");
    if (tempFile) {
      // Copier tous les enregistrements sauf le premier
      uint8_t buffer[sizeof(TICData)];
      while (file.available() >= (int)sizeof(TICData)) {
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
  if (uploadDataToCustomAPI(currentData)) {
    lastUploadedData = currentData;
    totalUploaded++;
  } else {
    failedUploads++;
  }
}

bool uploadDataToCustomAPI(TICData data) {
  Serial.println("📡 Upload vers API personnalisée...");

  // Parse config.api_url to extract host, path, and port
  String apiUrl = String(config.api_url);
  String host = "";
  String path = "";
  int port = 80;

  if (apiUrl.startsWith("https://")) {
    apiUrl = apiUrl.substring(8);
    port = 443;
  } else if (apiUrl.startsWith("http://")) {
    apiUrl = apiUrl.substring(7);
    port = 80;
  }

  int firstSlash = apiUrl.indexOf('/');
  if (firstSlash == -1) {
    host = apiUrl;
    path = "/";
  } else {
    host = apiUrl.substring(0, firstSlash);
    path = apiUrl.substring(firstSlash);
  }

  int colonIndex = host.indexOf(':');
  if (colonIndex != -1) {
    port = host.substring(colonIndex + 1).toInt();
    host = host.substring(0, colonIndex);
  }

  Serial.printf("   Connexion à l'hôte: %s, port: %d\n", host.c_str(), port);

  // Utiliser WiFiClientSecure pour HTTPS, WiFiClient pour HTTP
  WiFiClient client;
  WiFiClientSecure clientSecure;

  if (port == 443) {
    clientSecure.setInsecure(); // Contourne la validation du certificat
    if (!clientSecure.connect(host.c_str(), port)) {
      Serial.println("❌ Erreur connexion HTTPS à l'API personnalisée");
      return false;
    }
  } else {
    if (!client.connect(host.c_str(), port)) {
      Serial.println("❌ Erreur connexion HTTP à l'API personnalisée");
      return false;
    }
  }

  // Format timestamp to YYYY-MM-DD HH:MM:SS
  char timestamp_str[24]; // YYYY-MM-DD%20HH:MM:SS + null terminator (21 chars + 1 null = 22)
  if (data.hasValidTimestamp) {
    time_t temp_ts = data.timestamp;
    struct tm* tm_info = gmtime(&temp_ts);
    strftime(timestamp_str, sizeof(timestamp_str), "%Y-%m-%d%%20%H:%M:%S", tm_info);
  } else {
    strcpy(timestamp_str, ""); // Empty if no valid timestamp
  }

  // Construction de l'URL pour votre API personnalisée
  String url = path;
  url += "?api_key=";
  url += config.api_key;
  
  if (data.hasValidTimestamp) {
    url += "&timestamp=";
    url += timestamp_str;
  }
  
  url += "&papp=" + String(data.sinsts);                    // Puissance apparente (SINSTS)
  url += "&hchc=" + String(data.easf02 / 1000.0, 2);        // Index HC en kWh (2 décimales)
  url += "&hchp=" + String(data.easf01 / 1000.0, 2);        // Index HP en kWh (2 décimales)
  url += "&ptec=" + String(data.ntarf);                     // Tarif actuel (NTARF)

  Serial.printf("📡 Upload vers API: PAPP:%dW | HCHC:%.1fkWh | HCHP:%.1fkWh | PTEC:%d | TS:%s\n",
                data.sinsts, 
                data.easf02 / 1000.0, 
                data.easf01 / 1000.0,
                data.ntarf,
                data.hasValidTimestamp ? "OUI" : "NON");
  
  // DEBUG: Afficher l'URL complète envoyée à votre API
  Serial.println("🌐 URL API complète:");
  Serial.println("   " + host + url);

  // Sélectionner le bon client pour l'envoi
  WiFiClient* activeClient = (port == 443) ? &clientSecure : &client;

  // Envoi de la requête
  activeClient->print(String("GET ") + url + " HTTP/1.1\r\n" +
               "Host: " + host + "\r\n" +
               "User-Agent: ESP8266/1.0\r\n" +
               "Connection: close\r\n\r\n");

  bool success = false;
  String responseBody = "";

  // Attendre la réponse
  unsigned long timeout = millis();
  while (activeClient->available() == 0) {
    if (millis() - timeout > 5000) {
      Serial.println(">>> Client Timeout !");
      activeClient->stop();
      return false;
    }
  }

  // Lire la réponse en ignorant les en-têtes
  if (activeClient->find("\r\n\r\n")) {
    responseBody = activeClient->readString();
  }
  
  activeClient->stop();

  Serial.print("   Réponse API brute: ");
  Serial.println(responseBody);

  if (responseBody.length() == 0) {
      Serial.println("❌ Réponse API vide.");
      // Stocker un message d'erreur
      lastApiMessages[apiMessageIndex].timestamp = millis();
      strlcpy(lastApiMessages[apiMessageIndex].message, "Erreur: Reponse API vide", sizeof(lastApiMessages[apiMessageIndex].message));
      apiMessageIndex = (apiMessageIndex + 1) % MAX_API_MESSAGES;
      return false;
  }

  // Extraire uniquement le bloc JSON de la réponse
  int jsonStart = responseBody.indexOf('{');
  int jsonEnd = responseBody.lastIndexOf('}');

  if (jsonStart == -1 || jsonEnd == -1 || jsonEnd < jsonStart) {
    Serial.println("❌ Bloc JSON non trouvé dans la réponse.");
    lastApiMessages[apiMessageIndex].timestamp = millis();
    strlcpy(lastApiMessages[apiMessageIndex].message, "Erreur: Bloc JSON introuvable", sizeof(lastApiMessages[apiMessageIndex].message));
    apiMessageIndex = (apiMessageIndex + 1) % MAX_API_MESSAGES;
    return false;
  }

  String jsonString = responseBody.substring(jsonStart, jsonEnd + 1);
  Serial.print("   Bloc JSON extrait: ");
  Serial.println(jsonString);

  StaticJsonDocument<200> responseDoc; // Taille adaptée pour une petite réponse JSON
  DeserializationError error = deserializeJson(responseDoc, jsonString);

  if (!error) {
    const char* status = responseDoc["status"] | "";
    const char* message = responseDoc["message"] | "";

    if (strcmp(status, "success") == 0) {
      success = true;
    }

    // Stocker le message dans lastApiMessages
    lastApiMessages[apiMessageIndex].timestamp = millis();
    strlcpy(lastApiMessages[apiMessageIndex].message, message, sizeof(lastApiMessages[apiMessageIndex].message));
    apiMessageIndex = (apiMessageIndex + 1) % MAX_API_MESSAGES; // Incrémenter et boucler

    Serial.printf("   Message API: %s\n", message);

  } else {
    Serial.printf("❌ Erreur parsing réponse API: %s\n", error.c_str());
  }

  // Double flash LED pour confirmer upload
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

  // Chargement config WiFi + API Personnalisée + Intervalles
  strlcpy(config.wifi_ssid, doc["wifi_ssid"] | "", sizeof(config.wifi_ssid));
  strlcpy(config.wifi_password, doc["wifi_password"] | "", sizeof(config.wifi_password));
  strlcpy(config.api_url, doc["api_url"] | "", sizeof(config.api_url));
  strlcpy(config.api_key, doc["api_key"] | "", sizeof(config.api_key));
  config.collectInterval = doc["collectInterval"] | 30000;
  config.uploadInterval = doc["uploadInterval"] | 30000;

  // Vérification que les champs essentiels sont remplis
  if (strlen(config.wifi_ssid) == 0 || strlen(config.api_url) == 0 || strlen(config.api_key) == 0) {
    Serial.println("❌ Configuration incomplète");
    return false;
  }

  Serial.println("✅ Configuration chargée");
  Serial.printf("   WiFi SSID: %s\n", config.wifi_ssid);
  Serial.printf("   API URL: %s\n", config.api_url);
  Serial.printf("   API Key: %s\n", config.api_key);
  return true;
}

void saveConfig() {
  StaticJsonDocument<512> doc;
  doc["wifi_ssid"] = config.wifi_ssid;
  doc["wifi_password"] = config.wifi_password;
  doc["api_url"] = config.api_url;
  doc["api_key"] = config.api_key;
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
  Serial.println("3. Configurez WiFi + API Key");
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
            ℹ️ Configurez votre réseau WiFi et votre clé API pour démarrer la surveillance.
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
                <label>URL de l'API Personnalisée</label>
                <input type="text" name="api_url" id="api_url" required placeholder="Ex: http://localhost/statelec/public/api/data">
            </div>

            <div class="form-group">
                <label>Clé API Personnalisée</label>
                <input type="text" name="api_key" id="api_key" required maxlength="50" placeholder="Votre clé API">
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
      const char* api_url = doc["api_url"];
      const char* api_key = doc["api_key"];
      int collect = doc["collect"] | 30;
      int upload = doc["upload"] | 30;

      if (!ssid || !password || !api_url || !api_key || strlen(ssid) == 0 || strlen(api_url) == 0 || strlen(api_key) == 0) {
        request->send(400, "application/json", "{\"status\":\"error\",\"message\":\"Champs manquants\"}");
        return;
      }

      // Sauvegarde de la configuration
      strlcpy(config.wifi_ssid, ssid, sizeof(config.wifi_ssid));
      strlcpy(config.wifi_password, password, sizeof(config.wifi_password));
      strlcpy(config.api_url, api_url, sizeof(config.api_url));
      strlcpy(config.api_key, api_key, sizeof(config.api_key));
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
    request->send(LittleFS, "/index.html", "text/html");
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
    doc["hasValidTimestamp"] = currentData.hasValidTimestamp;
    doc["apiUrl"] = config.api_url;  // URL de votre API personnalisée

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
        if (doc.containsKey("api_url")) {
          strlcpy(config.api_url, doc["api_url"], sizeof(config.api_url));
        }
        if (doc.containsKey("api_key")) {
          strlcpy(config.api_key, doc["api_key"], sizeof(config.api_key));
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

  // API: 5 derniers enregistrements locaux
  webServer.on("/api/local-records", HTTP_GET, [](AsyncWebServerRequest *request){
    StaticJsonDocument<1024> doc;
    JsonArray records = doc.createNestedArray("records");
    
    if (localRecordsCount > 0) {
      File file = LittleFS.open(DATA_FILE, "r");
      if (file) {
        // Calculer combien d'enregistrements lire (max 5)
        int recordsToRead = min(5, (int)localRecordsCount);
        int totalRecords = localRecordsCount;
        
        // Positionner le curseur pour lire les derniers enregistrements
        int startPos = (totalRecords - recordsToRead) * sizeof(TICData);
        file.seek(startPos, SeekSet);
        
        // Lire les enregistrements
        for (int i = 0; i < recordsToRead; i++) {
          TICData data;
          size_t bytesRead = file.read((uint8_t*)&data, sizeof(TICData));
          
          if (bytesRead == sizeof(TICData) && data.hasValidTimestamp) {
            JsonObject record = records.createNestedObject();
            record["timestamp"] = data.timestamp;
            record["sinsts"] = data.sinsts;
            record["irms1"] = data.irms1;
            record["easf01"] = data.easf01;
            record["easf02"] = data.easf02;
            record["smaxsn"] = data.smaxsn;
            record["tarif"] = data.ntarf;
            
            // Ajouter l'horodate formatée pour éviter les conversions JavaScript
            if (strlen(currentHorodate) == 12) {
              String horodateFormatee = String(currentHorodate[4]) + String(currentHorodate[5]) + "/" +
                                      String(currentHorodate[2]) + String(currentHorodate[3]) + "/" +
                                      String(currentHorodate[0]) + String(currentHorodate[1]) + " " +
                                      String(currentHorodate[6]) + String(currentHorodate[7]) + ":" +
                                      String(currentHorodate[8]) + String(currentHorodate[9]) + ":" +
                                      String(currentHorodate[10]) + String(currentHorodate[11]);
              record["horodate_formatee"] = horodateFormatee;
            }
          }
        }
        file.close();
      }
    }
    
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

  // API: Derniers messages API
  webServer.on("/api/last_messages", HTTP_GET, [](AsyncWebServerRequest *request){
    StaticJsonDocument<512> doc;
    JsonArray messages = doc.createNestedArray("messages");

    // Parcourir les messages dans l'ordre chronologique (du plus ancien au plus récent)
    for (int i = 0; i < MAX_API_MESSAGES; i++) {
      int idx = (apiMessageIndex + i) % MAX_API_MESSAGES;
      if (lastApiMessages[idx].timestamp != 0) { // Si le message est valide (non vide)
        JsonObject msg = messages.createNestedObject();
        msg["timestamp"] = lastApiMessages[idx].timestamp;
        msg["message"] = lastApiMessages[idx].message;
      }
    }
    
    String response;
    serializeJson(doc, response);
    request->send(200, "application/json", response);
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
  doc["ts"] = currentData.hasValidTimestamp ? currentData.timestamp : 0;
  doc["p"] = currentData.sinsts;
  doc["i"] = currentData.irms1;
  doc["u"] = currentData.urms1;
  doc["hp"] = currentData.easf01;
  doc["hc"] = currentData.easf02;
  doc["pmax"] = currentData.smaxsn;
  doc["tarif"] = currentData.ntarf;
  doc["tarif_str"] = (currentData.ntarf == 1) ? "HC" : "HP";
  doc["tic_connected"] = ticDataReceived;  // Indique si le compteur TIC est connecté
  doc["has_timestamp"] = currentData.hasValidTimestamp;  // Indique si l'horodate TIC est valide
  
  // Ajouter l'horodate déjà formatée pour éviter les conversions JavaScript
  if (currentData.hasValidTimestamp) {
    // Formater l'horodate TIC directement depuis currentHorodate
    if (strlen(currentHorodate) == 12) {
      String horodateFormatee = String(currentHorodate[4]) + String(currentHorodate[5]) + "/" +
                              String(currentHorodate[2]) + String(currentHorodate[3]) + "/" +
                              String(currentHorodate[0]) + String(currentHorodate[1]) + " " +
                              String(currentHorodate[6]) + String(currentHorodate[7]) + ":" +
                              String(currentHorodate[8]) + String(currentHorodate[9]) + ":" +
                              String(currentHorodate[10]) + String(currentHorodate[11]);
      doc["horodate_formatee"] = horodateFormatee;
    }
  }

  String response;
  serializeJson(doc, response);
  ws.textAll(response);
}

