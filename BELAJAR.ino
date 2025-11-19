
/*
  Pendeteksi Makanan Busuk - ESP32 + MQ-135 + MQ-4
  Versi Super Sensitif
  Didesain agar cepat mendeteksi gas basi (amonia, metana, CO2)
*/

#include <WiFi.h>
#include <WebServer.h>
#include <Preferences.h>

void handleRoot();
void handleDataJson();
void handleCalibrateEndpoint();
void handleNotFound();
void doCalibration();

const char* WIFI_SSID = "ESP 32";     
const char* WIFI_PASS = "12345678"; 

// Pin sensor dan tombol
const int PIN_MQ135 = 34;
const int PIN_MQ4   = 35;
const int PIN_CAL_BTN = 27; 
const int PIN_LED = 2;

// Pengaturan ADC dan sensitivitas
const int NUM_SAMPLES = 8;
const int ADC_MAX_EXPECTED_MQ135 = 2200; // lebih kecil → lebih sensitif
const int ADC_MAX_EXPECTED_MQ4   = 2200;
const float SENSITIVITY_BOOST = 2.3; // tingkatkan ke 2.0 kalau masih kurang

// Faktor gas
float factorNH3_from_MQ135 = 0.7;
float factorCO2_from_MQ135 = 0.3;

WebServer server(80);
Preferences prefs;

int baseline_mq135 = 0;
int baseline_mq4 = 0;
int samples_mq135[NUM_SAMPLES];
int samples_mq4[NUM_SAMPLES];
int sampleIndex = 0;

unsigned long lastBtnMillis = 0;
const unsigned long LONG_PRESS_MS = 1500;

void setup() {
  Serial.begin(115200);
  pinMode(PIN_CAL_BTN, INPUT_PULLUP);
  pinMode(PIN_LED, OUTPUT);

  analogReadResolution(12);
  analogSetPinAttenuation(PIN_MQ135, ADC_11db);
  analogSetPinAttenuation(PIN_MQ4, ADC_11db);

  prefs.begin("mq_cal", false);
  baseline_mq135 = prefs.getInt("base135", -1);
  baseline_mq4 = prefs.getInt("base4", -1);

  int initVal135 = analogRead(PIN_MQ135);
  int initVal4 = analogRead(PIN_MQ4);
  for (int i = 0; i < NUM_SAMPLES; i++) {
    samples_mq135[i] = initVal135;
    samples_mq4[i] = initVal4;
  }

  if (baseline_mq135 < 0 || baseline_mq4 < 0) {
    doCalibration();
  } else {
    Serial.printf("Baseline tersimpan: MQ135=%d , MQ4=%d\n", baseline_mq135, baseline_mq4);
  }

  WiFi.mode(WIFI_STA);
  WiFi.begin(WIFI_SSID, WIFI_PASS);
  Serial.printf("Menghubungkan ke WiFi '%s' ...\n", WIFI_SSID);
  int retry = 0;
  while (WiFi.status() != WL_CONNECTED && retry < 20) {
    delay(500);
    Serial.print(".");
    retry++;
  }

  if (WiFi.status() == WL_CONNECTED) {
    Serial.println("\nWiFi Terhubung!");
    Serial.print("Alamat IP: ");
    Serial.println(WiFi.localIP());
    digitalWrite(PIN_LED, HIGH);
  } else {
    WiFi.mode(WIFI_AP);
    WiFi.softAP("ESP32-Detector");
    Serial.print("\nMode AP aktif. IP: ");
    Serial.println(WiFi.softAPIP());
  }

  server.on("/", HTTP_GET, handleRoot);
  server.on("/data", HTTP_GET, handleDataJson);
  server.on("/calibrate", HTTP_GET, handleCalibrateEndpoint);
  server.onNotFound(handleNotFound);
  server.begin();

  Serial.println("Web server siap dijalankan.");
}

void loop() {
  server.handleClient();

  int raw135 = analogRead(PIN_MQ135);
  int raw4 = analogRead(PIN_MQ4);

  samples_mq135[sampleIndex] = raw135;
  samples_mq4[sampleIndex] = raw4;
  sampleIndex = (sampleIndex + 1) % NUM_SAMPLES;

  if (digitalRead(PIN_CAL_BTN) == LOW) {
    delay(20);
    if (digitalRead(PIN_CAL_BTN) == LOW) doCalibration();
  }

  delay(1000); // pembacaan lebih cepat
}

int getAverage(int *arr) {
  long sum = 0;
  for (int i = 0; i < NUM_SAMPLES; i++) sum += arr[i];
  return (int)(sum / NUM_SAMPLES);
}

float computePercentFromBaseline(int avg, int baseline, int adcMaxExpected) {
  float diff = avg - baseline;
  if (diff < 0) diff = 0;
  float pct = (diff / (adcMaxExpected - baseline)) * 100.0 * SENSITIVITY_BOOST;
  if (pct > 100) pct = 100;
  return pct;
}

void doCalibration() {
  int avg135 = getAverage(samples_mq135);
  int avg4 = getAverage(samples_mq4);
  baseline_mq135 = avg135;
  baseline_mq4 = avg4;
  prefs.putInt("base135", baseline_mq135);
  prefs.putInt("base4", baseline_mq4);
  Serial.printf("Kalibrasi baru: MQ135=%d , MQ4=%d\n", baseline_mq135, baseline_mq4);
  for (int i = 0; i < 3; i++) {
    digitalWrite(PIN_LED, LOW); delay(150);
    digitalWrite(PIN_LED, HIGH); delay(150);
  }
}

void handleRoot() {
  String html = R"rawliteral(
<!DOCTYPE html>
<html>
<head>
<meta charset="utf-8">
<title>Pendeteksi Makanan Basi</title>
<style>
  body {background:linear-gradient(#bdecb6,#7bd07b);font-family:Arial;text-align:center;color:#013220;}
  .card{background:white;max-width:850px;margin:20px auto;padding:18px;border-radius:16px;box-shadow:0 4px 20px rgba(0,0,0,0.1);}
  .btn{background:#0b7a2d;color:white;padding:8px 12px;border-radius:8px;cursor:pointer;border:none;margin:4px;}
  canvas{width:100%!important;height:350px!important;}
  h2{color:#064d21;}
</style>
</head>
<body>
<h1>Pendeteksi Makanan Basi</h1>
<div class="card">
  <button class="btn" onclick="calibrate()">Kalibrasi</button>
  <button class="btn" onclick="location.reload()">Refresh</button>
  <canvas id="chart"></canvas>
  <h2 id="statusText">Mendeteksi kondisi makanan...</h2>
</div>

<script src="https://cdn.jsdelivr.net/npm/chart.js"></script>
<script>
const ctx=document.getElementById('chart').getContext('2d');
const chart=new Chart(ctx,{
  type:'bar',
  data:{labels:['Amonia','CO₂','Metana'],datasets:[{data:[0,0,0],backgroundColor:['#2a9d8f','#e9c46a','#f4a261'],borderRadius:8}]},
  options:{scales:{y:{beginAtZero:true,max:100}}}
});
async function updateData(){
  const r=await fetch('/data');
  const j=await r.json();
  chart.data.datasets[0].data=[j.ammonia,j.co2,j.methane];
  chart.update();

  let msg="Makanan Segar ✅";
  if (j.ammonia>40 || j.methane>35) msg="⚠️ Makanan Mulai Basi";
  if (j.ammonia>70 || j.methane>60) msg="❌ Makanan Sudah Basi!";
  document.getElementById("statusText").innerText=msg;
}
async function calibrate(){
  const r=await fetch('/calibrate');
  const t=await r.text();alert(t);
}
setInterval(updateData,1500);
updateData();
</script>
</body>
</html>
)rawliteral";
  server.send(200,"text/html",html);
}

void handleDataJson() {
  int avg135 = getAverage(samples_mq135);
  int avg4 = getAverage(samples_mq4);
  float p_mq135 = computePercentFromBaseline(avg135, baseline_mq135, ADC_MAX_EXPECTED_MQ135);
  float p_mq4 = computePercentFromBaseline(avg4, baseline_mq4, ADC_MAX_EXPECTED_MQ4);

  float pctNH3 = p_mq135 * factorNH3_from_MQ135;
  float pctCO2 = p_mq135 * factorCO2_from_MQ135;
  float pctCH4 = p_mq4;

  String json = "{";
  json += "\"ammonia\":" + String(pctNH3,1) + ",";
  json += "\"co2\":" + String(pctCO2,1) + ",";
  json += "\"methane\":" + String(pctCH4,1);
  json += "}";
  server.send(200,"application/json",json);
}

void handleCalibrateEndpoint() {
  doCalibration();
  server.send(200, "text/plain", "Kalibrasi baseline selesai dan disimpan.");
}

void handleNotFound() { server.send(404, "text/plain", "Not found"); }
