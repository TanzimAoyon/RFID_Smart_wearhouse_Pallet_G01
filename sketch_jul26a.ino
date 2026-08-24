#include <WiFi.h>
#include <WebServer.h>
#include <HardwareSerial.h>
#include <Wire.h>
#include <LiquidCrystal_I2C.h>
#include <LittleFS.h>
#include <ArduinoJson.h>

// --- Configuration ---
const char* WIFI_SSID = "Afifa";
const char* WIFI_PASSWORD = "11223344";

// --- Hardware Pins ---

const int GREEN_LED = 4;
const int RED_LED = 5;
const int BUZZER = 6;
const int RDM_RX_PIN = 17;
const int SDA_PIN = 2;
const int SCL_PIN = 3;

// --- Database File Path ---
const char* dbPath = "/products.json";

// --- Global RAM Cache for Fast Lookups ---
DynamicJsonDocument dbCache(4096);

// --- Object Declarations ---
HardwareSerial RFIDSerial(1);
WebServer server(80);
LiquidCrystal_I2C lcd(0x27, 16, 2); 

// --- Function Declarations ---
void processRFIDTag();
void handleRecognizedTag(String tagID, String productName);
void handleUnknownTag(String tagID);
void checkSerialCommands();
void enrollProductToDB(String tag, String name);
String getProductName(String tagID);
void updateDisplayIdle();
void handleStatus();
void handleEnroll();
void handleProductsList();
void loadDatabaseToRAM();

// --- Data Variables ---
const int BUFFER_SIZE = 14;
uint8_t buffer[BUFFER_SIZE];
int bufferIndex = 0;

String lastScannedTag = "";
int totalScans = 0;
unsigned long lastScanTime = 0;

// Non-blocking LED/Buzzer timers
unsigned long actionStartTime = 0;
bool actionActive = false;

// --- HTML Dashboard & Enrollment Page ---
const char index_html[] PROGMEM = R"rawliteral(
<!DOCTYPE HTML><html>
<head>
  <meta name="viewport" content="width=device-width, initial-scale=1">
  <title>Warehouse Tracker</title>
  <script src="https://cdnjs.cloudflare.com/ajax/libs/Chart.js/3.9.1/chart.min.js"></script>
  <style>
    :root { --bg: #f4f7f6; --card: #ffffff; --text: #333; --primary: #2980b9; --success: #2ecc71; --danger: #e74c3c; }
    body { font-family: sans-serif; background-color: var(--bg); color: var(--text); text-align: center; padding: 20px; margin: 0; }
    .container { max-width: 800px; margin: auto; }
    .card-container { display: flex; justify-content: center; gap: 20px; margin-bottom: 20px; flex-wrap: wrap; }
    .card { background: var(--card); padding: 20px; border-radius: 8px; box-shadow: 0 2px 5px rgba(0,0,0,0.1); flex: 1; min-width: 220px; }
    .value { font-size: 1.4em; font-weight: bold; color: var(--primary); margin-top: 5px; }
    .chart-box { background: var(--card); padding: 20px; border-radius: 8px; box-shadow: 0 2px 5px rgba(0,0,0,0.1); margin-bottom: 20px; }
    .form-group { display: flex; flex-direction: column; margin-bottom: 12px; text-align: left; }
    label { font-weight: bold; font-size: 0.9em; margin-bottom: 4px; }
    input, button { padding: 10px; border-radius: 6px; border: 1px solid #ccc; font-size: 1em; }
    input { background: #f9f9f9; }
    button { background: var(--primary); color: white; border: none; font-weight: bold; cursor: pointer; transition: 0.3s; margin-top: 10px; }
    button:hover { background: #1f6391; }
    table { width: 100%; border-collapse: collapse; margin-top: 10px; text-align: left; }
    th, td { padding: 10px; border-bottom: 1px solid #ddd; }
    th { background: #eaeded; color: #333; }
    .status-badge { display: inline-block; padding: 4px 8px; border-radius: 4px; font-size: 0.85em; font-weight: bold; }
  </style>
</head>
<body>
<div class="container">
  <h2>Warehouse RFID Live Dashboard</h2>
  
  <div class="card-container">
    <div class="card">
      <h3>Last Scanned Tag</h3>
      <div class="value" id="tag">Waiting for scan...</div>
      <div id="product-status" style="margin-top:10px;"></div>
    </div>
    <div class="card">
      <h3>Total Scans</h3>
      <div class="value" id="count">0</div>
    </div>
  </div>

  <div class="card-container">
    <div class="card">
      <h3 style="margin-top:0;">Enroll New Product</h3>
      <div class="form-group">
        <label>Tag ID (Auto-fills on scan)</label>
        <input type="text" id="enroll-tag" placeholder="Scan a tag first...">
      </div>
      <div class="form-group">
        <label>Product Name</label>
        <input type="text" id="enroll-name" placeholder="e.g., Electronics Crate A">
      </div>
      <button id="btn-enroll">Enroll Product</button>
    </div>

    <div class="card">
      <h3 style="margin-top:0;">Enrolled Database</h3>
      <table id="product-table">
        <tr><th>Tag ID</th><th>Product Name</th></tr>
      </table>
    </div>
  </div>

  <div class="chart-box"><canvas id="rfidCanvas"></canvas></div>
</div>

<script>
  var lastProcessedTag = "";
  var scanChart = null;

  window.addEventListener('DOMContentLoaded', function() {
    var enrollBtn = document.getElementById('btn-enroll');
    if (enrollBtn) {
      enrollBtn.addEventListener('click', enrollProduct);
    }

    var canvasElem = document.getElementById('rfidCanvas');
    if (canvasElem) {
      var ctx = canvasElem.getContext('2d');
      scanChart = new Chart(ctx, {
        type: 'line',
        data: { 
          labels: [], 
          datasets: [{ 
            label: 'Total Scans', 
            data: [], 
            borderColor: '#2980b9', 
            tension: 0.2,
            fill: false 
          }] 
        },
        options: {
          responsive: true,
          scales: {
            y: { beginAtZero: true }
          }
        }
      });
    }

    loadProducts();
  });

  setInterval(async function() {
    try {
      var res = await fetch('/api/data', { cache: 'no-store' });
      if (!res.ok) return;
      var data = await res.json();
      
      document.getElementById('count').innerText = data.count;

      if (data.tag && data.tag !== "") {
        document.getElementById('tag').innerText = data.tag;
        
        if (document.activeElement !== document.getElementById('enroll-tag')) {
          document.getElementById('enroll-tag').value = data.tag;
        }

        var statusElem = document.getElementById('product-status');
        if (data.known) {
          statusElem.innerHTML = '<span class="status-badge" style="background:#2ecc71; color:white;">MATCH: ' + data.name + '</span>';
        } else {
          statusElem.innerHTML = '<span class="status-badge" style="background:#e74c3c; color:white;">UNKNOWN TAG</span>';
        }

        if (data.tag !== lastProcessedTag && scanChart) {
          lastProcessedTag = data.tag;
          var time = new Date().toLocaleTimeString();
          scanChart.data.labels.push(time);
          scanChart.data.datasets[0].data.push(data.count);
          if (scanChart.data.labels.length > 10) {
            scanChart.data.labels.shift();
            scanChart.data.datasets[0].data.shift();
          }
          scanChart.update();
        }
      }
    } catch(e) {
      console.warn("Polling error");
    }
  }, 1000);

  async function loadProducts() {
    try {
      var res = await fetch('/api/products', { cache: 'no-store' });
      if (!res.ok) return;
      var data = await res.json();
      var table = "<tr><th>Tag ID</th><th>Product Name</th></tr>";
      for (var tag in data) {
        table += "<tr><td>" + tag + "</td><td>" + data[tag] + "</td></tr>";
      }
      document.getElementById('product-table').innerHTML = table;
    } catch(e) {}
  }

  async function enrollProduct() {
    var tag = document.getElementById('enroll-tag').value;
    var name = document.getElementById('enroll-name').value;
    if (!tag || !name) { alert("Please enter both Tag ID and Product Name."); return; }

    try {
      var res = await fetch('/api/enroll', {
        method: 'POST',
        headers: { 'Content-Type': 'application/json' },
        body: JSON.stringify({ tag: tag, name: name })
      });

      if (res.ok) {
        alert("Product Enrolled Successfully!");
        document.getElementById('enroll-name').value = "";
        loadProducts();
      } else {
        alert("Enrollment failed on server.");
      }
    } catch(e) {
      alert("Error sending enrollment request.");
    }
  }

  window.enrollProduct = enrollProduct;
</script>
</body>
</html>
)rawliteral";

void setup() {
  Serial.begin(115200);
  
  RFIDSerial.begin(9600, SERIAL_8N1, RDM_RX_PIN, -1);
  Wire.begin(SDA_PIN, SCL_PIN);

  pinMode(GREEN_LED, OUTPUT);
  pinMode(RED_LED, OUTPUT);
  pinMode(BUZZER, OUTPUT);

  digitalWrite(GREEN_LED, LOW);
  digitalWrite(RED_LED, LOW);

  lcd.init();
  lcd.backlight();
  lcd.setCursor(0, 0);
  lcd.print("Warehouse System");
  lcd.setCursor(0, 1);
  lcd.print("Booting Up...");

  if (!LittleFS.begin(true)) {
    Serial.println("LittleFS Mount Failed!");
    lcd.setCursor(0, 1);
    lcd.print("Storage Error!  ");
    return;
  }

  if (!LittleFS.exists(dbPath)) {
    File file = LittleFS.open(dbPath, FILE_WRITE);
    file.print("{}");
    file.close();
  }

  // Load Database into RAM on boot
  loadDatabaseToRAM();

  WiFi.begin(WIFI_SSID, WIFI_PASSWORD);
  while (WiFi.status() != WL_CONNECTED) {
    delay(500);
    Serial.print(".");
  }

  Serial.println("\nWiFi Connected: " + WiFi.localIP().toString());

  lcd.clear();
  lcd.setCursor(0, 0);
  lcd.print("WiFi Connected!");
  lcd.setCursor(0, 1);
  lcd.print(WiFi.localIP().toString());
  delay(2000);

  updateDisplayIdle();

  server.on("/", HTTP_GET, []() { server.send(200, "text/html", index_html); });
  server.on("/api/data", HTTP_GET, handleStatus);
  server.on("/api/products", HTTP_GET, handleProductsList);
  server.on("/api/enroll", HTTP_POST, handleEnroll);
  
  server.begin();
}

void loop() {
  server.handleClient();
  checkSerialCommands();

  // Non-blocking timer to reset LEDs & Buzzer
  if (actionActive && (millis() - actionStartTime > 600)) {
    digitalWrite(GREEN_LED, LOW);
    digitalWrite(RED_LED, LOW);
    noTone(BUZZER);
    actionActive = false;
  }

  // Read RFID Stream
  while (RFIDSerial.available() > 0) {
    uint8_t incomingByte = RFIDSerial.read();
    
    if (incomingByte == 0x02) { bufferIndex = 0; }
    buffer[bufferIndex] = incomingByte;
    bufferIndex++;

    if (bufferIndex == BUFFER_SIZE && buffer[BUFFER_SIZE - 1] == 0x03) {
      processRFIDTag();
      bufferIndex = 0; 
    }
  }

  // Clear idle screen after 6 seconds
  if (millis() - lastScanTime > 6000 && lastScannedTag != "") {
    lastScannedTag = "";
    updateDisplayIdle();
  }
}

void loadDatabaseToRAM() {
  File file = LittleFS.open(dbPath, "r");
  if (file) {
    dbCache.clear();
    deserializeJson(dbCache, file);
    file.close();
  }
}

// --- RFID Scan Handling ---
void processRFIDTag() {
  String tagID = "";
  for (int i = 1; i < 11; i++) { 
    tagID += (char)buffer[i];
  }

  if (tagID != lastScannedTag || (millis() - lastScanTime > 3000)) {
    lastScannedTag = tagID;
    totalScans++;
    lastScanTime = millis();

    String productName = getProductName(tagID);

    if (productName != "") {
      handleRecognizedTag(tagID, productName);
    } else {
      handleUnknownTag(tagID);
    }
  }
}

void handleRecognizedTag(String tagID, String productName) {
  Serial.println("\n[VALID] Tag: " + tagID + " | Product: " + productName);

  lcd.clear();
  lcd.setCursor(0, 0);
  lcd.print("MATCH FOUND!");
  lcd.setCursor(0, 1);
  lcd.print(productName.length() > 16 ? productName.substring(0, 16) : productName);

  digitalWrite(GREEN_LED, HIGH);
  tone(BUZZER, 2000, 150);
  actionStartTime = millis();
  actionActive = true;
}

void handleUnknownTag(String tagID) {
  Serial.println("\n[UNKNOWN] Tag: " + tagID);

  lcd.clear();
  lcd.setCursor(0, 0);
  lcd.print("UNKNOWN TAG!");
  lcd.setCursor(0, 1);
  lcd.print("ID:" + tagID);

  digitalWrite(RED_LED, HIGH);
  tone(BUZZER, 800, 300);
  actionStartTime = millis();
  actionActive = true;
}

void checkSerialCommands() {
  if (Serial.available() > 0) {
    String input = Serial.readStringUntil('\n');
    input.trim();
    if (input.length() == 0) return;

    if (input.startsWith("ENROLL:")) {
      int firstColon = input.indexOf(':');
      int secondColon = input.indexOf(':', firstColon + 1);

      if (secondColon != -1) {
        String tag = input.substring(firstColon + 1, secondColon);
        String name = input.substring(secondColon + 1);
        tag.trim();
        name.trim();
        enrollProductToDB(tag, name);
      }
    } else if (lastScannedTag != "") {
      enrollProductToDB(lastScannedTag, input);
    }
  }
}

void enrollProductToDB(String tag, String name) {
  dbCache[tag] = name;

  File file = LittleFS.open(dbPath, FILE_WRITE);
  if (file) {
    serializeJson(dbCache, file);
    file.close();
  }

  Serial.println("\n[ENROLLED] Tag: " + tag + " => " + name);

  lcd.clear();
  lcd.setCursor(0, 0);
  lcd.print("TAG ENROLLED!");
  lcd.setCursor(0, 1);
  lcd.print(name.length() > 16 ? name.substring(0, 16) : name);

  digitalWrite(GREEN_LED, HIGH);
  digitalWrite(RED_LED, HIGH);
  tone(BUZZER, 1500, 150);
  actionStartTime = millis();
  actionActive = true;
}

// Fast RAM Lookup (Zero File Read Delay)
String getProductName(String tagID) {
  if (dbCache.containsKey(tagID)) {
    return dbCache[tagID].as<String>();
  }
  return "";
}

void updateDisplayIdle() {
  lcd.clear();
  lcd.setCursor(0, 0);
  lcd.print("Ready to Scan...");
  lcd.setCursor(0, 1);
  lcd.print("Total Scans: " + String(totalScans));
}

// --- API Endpoints ---
void handleStatus() {
  StaticJsonDocument<256> doc;
  doc["tag"] = lastScannedTag;
  doc["count"] = totalScans;

  if (lastScannedTag != "") {
    String name = getProductName(lastScannedTag);
    if (name != "") {
      doc["known"] = true;
      doc["name"] = name;
    } else {
      doc["known"] = false;
      doc["name"] = "";
    }
  } else {
    doc["known"] = false;
    doc["name"] = "";
  }

  String response;
  serializeJson(doc, response);

  server.sendHeader("Access-Control-Allow-Origin", "*");
  server.sendHeader("Cache-Control", "no-cache");
  server.send(200, "application/json", response);
}

void handleProductsList() {
  String response;
  serializeJson(dbCache, response);

  server.sendHeader("Access-Control-Allow-Origin", "*");
  server.sendHeader("Cache-Control", "no-cache");
  server.send(200, "application/json", response);
}

void handleEnroll() {
  if (!server.hasArg("plain")) {
    server.send(400, "text/plain", "Body missing");
    return;
  }
  
  String body = server.arg("plain");
  StaticJsonDocument<256> newDoc;
  DeserializationError err = deserializeJson(newDoc, body);

  if (err) {
    server.send(400, "text/plain", "Invalid JSON");
    return;
  }

  String tag = newDoc["tag"].as<String>();
  String name = newDoc["name"].as<String>();

  enrollProductToDB(tag, name);

  server.sendHeader("Access-Control-Allow-Origin", "*");
  server.send(200, "text/plain", "OK");
}