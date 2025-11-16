# ⚡ Linky Monitor v2.0

**Système de monitoring intelligent pour compteurs Linky français**

Ce projet permet de collecter automatiquement les données de consommation électrique de votre compteur Linky via le protocole TIC (Télé-Information Client). Il envoie ensuite ces données vers une API personnalisée, offre une interface web en temps réel et assure une persistance locale des données en cas de coupure réseau.

---

## 📋 Table des matières

- [Fonctionnalités](#-fonctionnalités)
- [Matériel requis](#-matériel-requis)
- [Installation et Premier démarrage](#-installation-et-premier-démarrage)
- [Utilisation de l'interface web](#-utilisation-de-linterface-web)
- [Indicateurs LED](#-indicateurs-led)
- [Dépannage](#-dépannage)
- [FAQ](#-faq)
- [Détails techniques pour développeurs](#-détails-techniques-pour-développeurs)
- [Ressources](#-ressources)
- [Licence](#-licence)
- [Contributions](#-contributions)
- [Support](#-support)

---

## ✨ Fonctionnalités

- ✅ **Lecture TIC en temps réel** : Récupération des données de votre compteur Linky.
- ✅ **Upload API Personnalisée** : Envoi automatique des données vers votre propre service web. Conçu pour fonctionner avec l'application **Statelec**, mais facilement adaptable.
- ✅ **Persistance locale** : Stockage des données sur l'appareil (jusqu'à 41h) en cas de coupure WiFi.
- ✅ **Interface web** : Un tableau de bord accessible via navigateur pour visualiser les données en temps réel et configurer l'appareil.
- ✅ **Configuration facile** : Un portail captif (comme dans les hôtels) pour configurer le WiFi, l'URL de votre API et la clé API.
- ✅ **Résilience WiFi** : Collecte continue des données même sans WiFi, avec reconnexion automatique.
- ✅ **Réinitialisation** : Possibilité de réinitialiser la configuration via l'interface web ou un bouton physique.
- ✅ **Historique des messages API** : Affichage des 3 dernières réponses de votre API directement sur le tableau de bord.

### 📊 Données collectées et envoyées

| Donnée | Description | Paramètre API |
|---------------|-------------|---------------|
| `SINSTS` | Puissance instantanée (W) | `papp` |
| `EASF01` | Index Heures Pleines (kWh) | `hchp` |
| `EASF02` | Index Heures Creuses (kWh) | `hchc` |
| `NTARF` | Tarif actuel (1=HC, 2=HP) | `ptec` |
| `DATE` | Horodate de la mesure | `timestamp` |

---

## 🛠️ Matériel requis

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

> ⚠️ **Important** : Le Linky TIC fournit un signal série inversé. Utilisez D7 en SoftwareSerial avec polarité correcte.

---

## 📦 Installation et Premier démarrage

### 1. Prérequis

- **PlatformIO** : Un environnement de développement pour l'embarqué. [Installation](https://platformio.org/install)
- **Git** (optionnel) : Pour cloner le projet.

### 2. Téléchargement du projet

```bash
git clone https://github.com/votre-repo/LinkyMonitor.git
cd LinkyMonitor
```
Ou téléchargez le ZIP du projet.

### 3. Compilation et Téléversement (Flash)

```bash
# Installe les dépendances et compile le projet
pio run

# Compile et téléverse le firmware sur votre Wemos D1 Mini
pio run -t upload

# Pour voir les messages de l'appareil (débogage)
pio device monitor -b 115200
```

### 4. Configuration initiale (Portail Captif)

Au premier démarrage (ou après une réinitialisation), le module crée son propre réseau WiFi :

1.  **Connectez-vous au WiFi** : Cherchez le réseau `LinkyMonitor_SETUP` (pas de mot de passe).
2.  **Ouvrez votre navigateur** : Un portail de configuration devrait s'ouvrir automatiquement. Sinon, allez sur `http://192.168.4.1`.
3.  **Remplissez le formulaire** :
    *   Nom (SSID) et mot de passe de votre réseau WiFi domestique.
    *   **URL de votre API personnalisée** (ex: `http://orwell.alwaysdata.net/api/data`).
    *   **Clé API personnalisée** (fournie par votre service API).
    *   Intervalles de collecte et d'upload (par défaut 30 secondes).
4.  **Cliquez sur "Save"** : Le module redémarre et se connecte à votre WiFi.

### 5. Vérification

Après le redémarrage, ouvrez le moniteur série (`pio device monitor -b 115200`). Vous devriez voir des messages de connexion réussie et l'adresse IP de l'appareil.

---

## 💻 Utilisation de l'interface web

Accédez à l'adresse IP de votre module (ex: `http://192.168.1.100`) via votre navigateur.

Le tableau de bord affiche en temps réel :
*   **Puissance instantanée**, **Courant**, **Tarif actuel** (HC/HP), **Horodate TIC**.
*   **Index de consommation** (Heures Pleines et Creuses en kWh), **Puissance maximale** de la journée.
*   Une section **Configuration** pour ajuster les intervalles et voir les statistiques d'upload.
*   Une section **Derniers messages API** affichant les 3 dernières réponses de votre service.

---

## 💡 Indicateurs LED

La LED bleue intégrée (GPIO2 / D4) fournit un feedback visuel :

| Pattern | Signification | Fréquence |
|---------|---------------|-----------|
| 🔵🔵 Double flash (200ms) | Upload API OK | 30s (configurable) |
| 🔴 LED allumée fixe | Erreur critique | Rare |

---

## 🛠️ Dépannage

### Problème : Le portail captif ne s'ouvre pas
1.  Ouvrez manuellement `http://192.168.4.1` dans votre navigateur.
2.  Désactivez les données mobiles sur votre smartphone.
3.  Oubliez le réseau WiFi et reconnectez-vous.

### Problème : WiFi ne se connecte pas
*   **Mauvais mot de passe** : Réinitialisez la configuration (voir FAQ) et reconfigurez.
*   **WiFi 5GHz** : L'ESP8266 ne supporte que le WiFi 2.4GHz.
*   **SSID caché** : Le portail de configuration ne détecte pas les réseaux cachés.

### Problème : Pas de données TIC
1.  **Câblage** : Vérifiez que I1 du Linky est sur D7 du Wemos, et I2 sur GND.
2.  **Activation TIC sur Linky** : Appuyez sur `+` pendant 3s, naviguez jusqu'à "Mode TIC", activez "Mode Standard".
3.  **Moniteur série** : Vérifiez les messages de l'appareil pour des erreurs.

### Problème : Upload API personnalisée échoue
1.  **URL et Clé API** : Vérifiez qu'elles sont correctement configurées.
2.  **Serveur API** : Testez l'URL de votre API dans un navigateur ou avec `curl` pour vérifier son accessibilité.
3.  **Réponse API** : Le moniteur série affichera la "Réponse API brute" et le "Bloc JSON extrait". Vérifiez si votre API renvoie un JSON valide.
4.  **Connexion Internet** : Vérifiez la connectivité de l'ESP8266.

### Problème : Buffer local plein
Si le WiFi est coupé ou l'API inaccessible pendant plus de 41 heures, le buffer local (5000 enregistrements) se remplit. Le système l'efface automatiquement et recommence à zéro.

### Problème : Interface web inaccessible
1.  Vérifiez que l'ESP8266 est connecté à votre WiFi et notez son adresse IP (via le moniteur série).
2.  Assurez-vous que votre appareil (PC/smartphone) est sur le même réseau WiFi.
3.  Désactivez temporairement votre pare-feu si nécessaire.

---

## ❓ FAQ

### Combien de temps de données peut-on stocker localement ?
Jusqu'à **5000 enregistrements**, soit environ **41.6 heures** (1.7 jours) avec l'intervalle par défaut de 30 secondes.

### Que se passe-t-il si le buffer est plein ?
Le système l'**efface automatiquement** et recommence à zéro.

### Peut-on changer les intervalles après configuration ?
**Oui**, via la section "Configuration" de l'interface web. Les changements sont immédiats.

### Le système consomme beaucoup de RAM ?
**Non**, grâce à un stockage binaire optimisé, la consommation de RAM est très faible (< 1 KB).

### Comment faire une sauvegarde de la configuration ?
La configuration est stockée dans `/config.json` sur la mémoire interne. Vous pouvez noter votre SSID, mot de passe, URL API et Clé API.

### Le module fonctionne-t-il avec Linky triphasé ?
**Oui**, mais par défaut, seules les données de la phase 1 sont collectées. Une modification du code est nécessaire pour les autres phases.

### Compatibilité avec mode TIC historique ?
**Non**, seul le **mode TIC standard** est supporté.

---

## ⚙️ Détails techniques pour développeurs

Cette section fournit des informations plus approfondies sur l'architecture et le fonctionnement interne du projet.

### Stack logiciel

```
┌─────────────────────────────────────────┐
│  Interface Web (HTML/CSS/JS)            │
│  - WebSocket temps réel                 │
│  - Design responsive                    │
└─────────────────────────────────────────┘
           ↕ WebSocket / REST API
┌─────────────────────────────────────────┐
│  ESPAsyncWebServer + WebSocket          │
│  - Routes HTTP                          │
│  - API REST (/api/config, /api/reset, /api/current, /api/local-records, /api/last_messages)   │
└─────────────────────────────────────────┘
           ↕
┌─────────────────────────────────────────┐
│  Logique métier (main.cpp)              │
│  - Tâche 1: Collecte TIC                │
│  - Tâche 2: Upload API personnalisée    │
│  - Gestion WiFi intelligente            │
└─────────────────────────────────────────┘
     ↕                    ↕
┌──────────────┐   ┌──────────────────────┐
│  LittleFS    │   │  API Personnalisée   │
│  - Config    │   │  - Votre service     │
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

Les données TIC sont stockées localement dans un format binaire optimisé sur LittleFS (`/tic_data.bin`).

**Structure `TICData` :**
```c
struct TICData {
  unsigned long timestamp;   // Horodate Unix de la mesure
  bool hasValidTimestamp;    // Indique si l'horodate est valide
  unsigned long easf01;      // Index Heures Pleines (Wh)
  unsigned long easf02;      // Index Heures Creuses (Wh)
  int sinsts;                // Puissance instantanée (W)
  int irms1;                 // Courant (A)
  int urms1;                 // Tension (V)
  int smaxsn;                // Puissance max du jour (W)
  int ntarf;                 // Tarif actuel (1=HC, 2=HP)
};
// Taille totale : ~33 bytes par enregistrement
```

### API REST (Détails supplémentaires)

#### URL d'upload des données (GET)

Le module envoie les données de consommation à une API personnalisée via une requête HTTP GET. L'URL de base de cette API (`api_url`) et la clé d'authentification (`api_key`) sont entièrement **paramétrables** via l'interface web de configuration du module.

**Structure de l'URL :**
`[URL_DE_BASE]?api_key=[VOTRE_CLE_API]&timestamp=[HORODATE_MESURE]&papp=[PUISSANCE_INST]&hchc=[INDEX_HC_KWH]&hchp=[INDEX_HP_KWH]&ptec=[TARIF_ACTUEL]`


**Paramètres :**

| Paramètre | Description | Format | Exemple |
|-----------|-------------|--------|---------|
| `api_key` | Clé d'authentification de votre API. | Chaîne | `AZERTY` |
| `timestamp` | Horodate de la mesure TIC. | `YYYY-MM-DD%20HH:MM:SS` | `2025-11-16%2014:30:00` |
| `papp` | Puissance apparente instantanée (W). | Entier | `1500` |
| `hchc` | Index Heures Creuses (kWh). | Flottant (2 décimales) | `12345.67` |
| `hchp` | Index Heures Pleines (kWh). | Flottant (2 décimales) | `9876.54` |
| `ptec` | Tarif actuel (1=HC, 2=HP). | Entier | `1` |

---

## 📚 Ressources

### Documentation officielle

- [Spécification TIC Enedis](https://www.enedis.fr/media/2035/download)
- [ESP8266 Arduino Core](https://arduino-esp8266.readthedocs.io/)
- [WiFiManager](https://github.com/tzapu/WiFiManager)

### Outils utiles

- [PlatformIO](https://platformio.org/)
- [Arduino IDE](https://www.arduino.cc/en/software) (alternative)

---

## 📄 Licence

**MIT License**

Copyright (c) 2025 LinkyMonitor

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

Version: 2.0 | Dernière mise à jour: Novembre 2025
