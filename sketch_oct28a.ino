#include <WiFi.h>
#include <PubSubClient.h>
#include <WiFiManager.h>
#include <ArduinoOTA.h>
#include <EEPROM.h>
#include <WebServer.h>
#include <DNSServer.h>
#include <ESPmDNS.h>
#include <ArduinoJson.h>
// --- NUEVO: Librería para WebSocket Server ---
#include <WebSocketsServer.h> 

// --- Pines ---
#define ECHOPIN 16
#define TRIGPIN 17
#define HABILITA_JSN 25
#define LED_ROJO 4
#define LED_VERDE 5
#define LED_AZUL 2

// --- EEPROM ---
#define EEPROM_SIZE 64
#define PROFUNDIDAD_ADDR 20 

// --- MQTT ---
const char* mqtt_server = "broker.emqx.io";
const char* mqtt_topic = "el/alma/dela/casaes/tecnologica/datos";
const char* mqtt_topic2 = "HAS/salida";

// --- Variables Globales ---
unsigned long previousMillis = 0;
const long interval = 180000; // 3 minutos

char datos[40];
int K = 13 ;
int Profundidad = 100;
bool alternarPulso = true;
const int NUM_LECTURAS = 80; // Número de lecturas para el promedio

// --- Instancias de objetos ---
WiFiClient espClient;
PubSubClient client(espClient);
WebServer server(80);
// --- NUEVO: Declaración del objeto WebSocket en el puerto 81 ---
WebSocketsServer webSocket = WebSocketsServer(81); 


// --- Funciones de colores LED ---
void rojo1() { digitalWrite(LED_ROJO, LOW); digitalWrite(LED_VERDE, HIGH); digitalWrite(LED_AZUL, HIGH); }
void verde1() { digitalWrite(LED_ROJO, HIGH); digitalWrite(LED_VERDE, LOW); digitalWrite(LED_AZUL, HIGH); }
void azul1() { digitalWrite(LED_ROJO, HIGH); digitalWrite(LED_VERDE, HIGH); digitalWrite(LED_AZUL, LOW); }
void amarillo1() { digitalWrite(LED_ROJO, LOW); digitalWrite(LED_VERDE, LOW); digitalWrite(LED_AZUL, HIGH); }
void violeta1() { digitalWrite(LED_ROJO, LOW); digitalWrite(LED_VERDE, HIGH); digitalWrite(LED_AZUL, LOW); }

// --- Página HTML para la configuración ---
void handleRoot() {
  String html = "<!DOCTYPE html><html><head><title>Configuracion Tanque</title>";
  html += "<meta name='viewport' content='width=device-width, initial-scale=1'>";
  html += "<style>body{font-family: Arial, sans-serif; text-align: center; background-color: #f0f0f0;}";
  html += ".container{max-width: 400px; margin: 50px auto; padding: 20px; background-color: #fff; border-radius: 10px; box-shadow: 0 4px 8px rgba(0,0,0,0.1);}";
  html += "input[type='number']{width: 80%; padding: 10px; margin: 10px 0; border-radius: 5px; border: 1px solid #ccc;}";
  html += "input[type='submit']{background-color: #4CAF50; color: white; padding: 14px 20px; margin: 8px 0; border: none; border-radius: 5px; cursor: pointer; width: 85%;}";
  html += "input[type='submit']:hover{background-color: #45a049;}</style></head>";
  html += "<body><div class='container'><h2>Configurar Profundidad del Tanque</h2>";
  html += "<p>Profundidad actual: " + String(Profundidad) + " cm</p>";
  html += "<form action='/save' method='POST'>";
  html += "<input type='number' name='profundidad' placeholder='Nueva profundidad (cm)' required>";
  html += "<input type='submit' value='Guardar y Reiniciar'>";
  html += "</form></div></body></html>";
  server.send(200, "text/html", html);
}

// --- Función para guardar la configuración ---
void handleSave() {
  if (server.hasArg("profundidad")) {
    String nuevaProfundidadStr = server.arg("profundidad");
    int nuevaProfundidad = nuevaProfundidadStr.toInt();

    if (nuevaProfundidad > 0 && nuevaProfundidad <= 500) {
      Profundidad = nuevaProfundidad;
      EEPROM.put(PROFUNDIDAD_ADDR, Profundidad);
      EEPROM.commit();
      Serial.print("Nueva Profundidad guardada en EEPROM: ");
      Serial.println(Profundidad);

      String html = "<!DOCTYPE html><html><head><title>Guardado</title>";
      html += "<meta http-equiv='refresh' content='5;url=/' />";
      html += "<style>body{font-family: Arial, sans-serif; text-align: center; padding-top: 50px;}</style></head>";
      html += "<body><h2>Configuracion guardada.</h2><p>El dispositivo se reiniciara en 5 segundos...</p></body></html>";
      server.send(200, "text/html", html);
      delay(5000);
      ESP.restart();
    } else {
      server.send(400, "text/plain", "Valor de profundidad invalido.");
    }
  } else {
    server.send(400, "text/plain", "Falta el parametro de profundidad.");
  }
}

// --- Función para leer el nivel del sensor con promediado ---
int leerPromedioNivel() {
  long sumDuration = 0;
  int numValidLectures = 0;

  digitalWrite(HABILITA_JSN, HIGH);
  delay(50);
  
  for(int i = 0; i < NUM_LECTURAS; i++) {
    digitalWrite(TRIGPIN, LOW);
    delayMicroseconds(10);
    digitalWrite(TRIGPIN, HIGH);
    delayMicroseconds(30);
    digitalWrite(TRIGPIN, LOW);
    
    long duration = pulseIn(ECHOPIN, HIGH, 30000); // 30ms timeout
    if (duration > 0) { // Check if a valid reading was taken
        sumDuration += duration;
        numValidLectures++;
    }
    delay(80); // Short delay between readings
  }

  digitalWrite(HABILITA_JSN, LOW);

  if (numValidLectures == 0) {
    Serial.println("No se obtuvieron lecturas válidas del sensor.");
    return -1; // Return -1 to indicate an error
  }
  
  long avgDuration = sumDuration / numValidLectures;
  // Corregido: Usar 0.0343 para velocidad del sonido y K como corrección
  long distance = (avgDuration * 0.0343 / 2) - K; 
  int porcentaje = 100 - ((distance * 100) / Profundidad);
  porcentaje = constrain(porcentaje, 0, 100);
  
  Serial.print("Promedio de distancia: ");
  Serial.print(distance);
  Serial.print(" cm, Porcentaje: ");
  Serial.print(porcentaje);
  Serial.println(" %");
  // Actualizar 'datos' con solo el porcentaje para el tópico 2
  sprintf(datos, "%d", porcentaje); 
  return porcentaje;
}

// --- NUEVO: Función de manejo de eventos WebSocket ---
void webSocketEvent(uint8_t num, WStype_t type, uint8_t * payload, size_t length) {
    // Este dispositivo solo envía datos, no necesita procesar comandos
    switch(type) {
        case WStype_DISCONNECTED:
            Serial.printf("[WS] Cliente %u desconectado\n", num);
            break;
        case WStype_CONNECTED: {
            IPAddress ip = webSocket.remoteIP(num);
            Serial.printf("[WS] Cliente %u conectado desde %d.%d.%d.%d\n", num, ip[0], ip[1], ip[2], ip[3]);
            // Al conectar un cliente, enviar inmediatamente el estado actual
            EnviaralInicio(); 
        }
            break;
        default:
            break;
    }
}

void setup() {
  Serial.begin(115200);
  EEPROM.begin(EEPROM_SIZE);

  EEPROM.get(PROFUNDIDAD_ADDR, Profundidad);
  if (Profundidad <= 0 || Profundidad > 500) {
    Profundidad = 100;
  }
  Serial.print("Profundidad leida de EEPROM: ");
  Serial.println(Profundidad);

  pinMode(TRIGPIN, OUTPUT);
  pinMode(ECHOPIN, INPUT_PULLUP);
  pinMode(HABILITA_JSN, OUTPUT);
  digitalWrite(HABILITA_JSN, LOW);

  pinMode(LED_ROJO, OUTPUT);
  pinMode(LED_VERDE, OUTPUT);
  pinMode(LED_AZUL, OUTPUT);
  digitalWrite(LED_ROJO, HIGH);
  digitalWrite(LED_VERDE, HIGH);
  digitalWrite(LED_AZUL, HIGH);

  WiFiManager wm;
  char profundidad_str[5];
  itoa(Profundidad, profundidad_str, 10);
  WiFiManagerParameter custom_profundidad("profundidad", "Profundidad Inicial (cm)", profundidad_str, 5);
  wm.addParameter(&custom_profundidad);

  amarillo1();
  if (!wm.autoConnect("ConfigurarTanqueAP", "password")) {
    Serial.println("Fallo al conectar y se alcanzó el tiempo de espera. Reiniciando...");
    delay(3000);
    ESP.restart();
  } else {
    Serial.println("Conectado a la red WiFi!");
    verde1();
  }
  
  String newProfStr = custom_profundidad.getValue();
  if (newProfStr.length() > 0) {
      int newProf = atoi(newProfStr.c_str());
      if (newProf > 0 && newProf <= 500 && newProf != Profundidad) {
          Profundidad = newProf;
          EEPROM.put(PROFUNDIDAD_ADDR, Profundidad);
          EEPROM.commit();
          Serial.print("Profundidad guardada desde WiFiManager: ");
          Serial.println(Profundidad);
      }
  }

  server.on("/", HTTP_GET, handleRoot);
  server.on("/save", HTTP_POST, handleSave);
  server.begin();
  Serial.println("Servidor HTTP iniciado.");

  // --- NUEVO: Inicialización del WebSocket Server ---
  webSocket.begin();
  webSocket.onEvent(webSocketEvent);
  Serial.println("WebSocket Server iniciado en puerto 81.");


  client.setServer(mqtt_server, 1883);
  ArduinoOTA.setHostname("Tanque Superior");
  ArduinoOTA.begin();
  EnviaralInicio();
}

void reconnect() {
  while (!client.connected()) {
    violeta1();
    Serial.print("Intentando conexion MQTT...");
    if (client.connect("ESP32TanqueCliente")) {
      Serial.println("conectado");
        EnviaralInicio();
      verde1();
      
    } else {
      Serial.print("fallo, rc=");
      Serial.print(client.state());
      Serial.println(" intentando de nuevo en 5 segundos");
      amarillo1();
      delay(5000);
    }
  }
}

void loop() {
  // --- NUEVO: Manejar clientes WebSocket en cada ciclo de loop ---
  webSocket.loop(); 

  ArduinoOTA.handle();
  server.handleClient();

  if (!client.connected()) {
    reconnect();
  }
  client.loop();

  unsigned long currentMillis = millis();
  if (currentMillis - previousMillis >= interval) {
    previousMillis = currentMillis;

    int porcentaje = leerPromedioNivel();
    
    DynamicJsonDocument doc(128);
    doc["nivel"] = porcentaje;

    if (alternarPulso) {
      doc["vida"] = "33";
      alternarPulso = false;
    } else {
      doc["vida"] = "21";
      alternarPulso = true;
    }

    char jsonBuffer[128];
    serializeJson(doc, jsonBuffer);
    
    // Publicar en MQTT
    client.publish(mqtt_topic2, datos, true);
    client.publish(mqtt_topic, jsonBuffer, false); 
    
    // --- NUEVO: Transmitir el JSON a todos los clientes WebSocket ---
    webSocket.broadcastTXT(jsonBuffer); 
    
    Serial.println("Datos publicados en MQTT y WS.");
  }
}

void EnviaralInicio()
{ 
  azul1();
  client.loop();
  delay(50);

  int porcentaje = leerPromedioNivel();
  
  DynamicJsonDocument doc(128);
  doc["nivel"] = porcentaje;

  // Se mantiene la lógica de pulso para el heartbeat
  if (alternarPulso) {
    doc["vida"] = "33";
    alternarPulso = false;
  } else {
    doc["vida"] = "21";
    alternarPulso = true;
  }

  char jsonBuffer[128];
  serializeJson(doc, jsonBuffer);
  
  // Publicar en MQTT
  client.publish(mqtt_topic2, datos, true);
  client.publish(mqtt_topic, jsonBuffer, false); 
  
  // --- NUEVO: Transmitir el JSON a todos los clientes WebSocket ---
  webSocket.broadcastTXT(jsonBuffer);
  
  Serial.println("Estado inicial publicado en MQTT y WS.");
}
