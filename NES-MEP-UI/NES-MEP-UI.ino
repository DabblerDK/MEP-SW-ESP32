// Links:
// Over the Air Update: https://lastminuteengineers.com/esp32-ota-web-updater-arduino-ide/
// Store Preferences in flash - see reboot command: https://randomnerdtutorials.com/esp32-save-data-permanently-preferences/
// AP mode: https://randomnerdtutorials.com/esp32-access-point-ap-web-server/

// Preferences
#include <Preferences.h>
#include <nvs_flash.h>
#include <WiFi.h>
#include <WiFiClient.h>
#include <WebServer.h>
#include <ESPmDNS.h>
#include "SPIFFS.h"
#include "NES-MEP.h"
#include "NES-MEP-RecoveryWebPages.h"
#include "NES-MEP-WebPages.h"
#include "NES-MEP-MQTT.cpp"
#include <PubSubClient.h> 
/*
extern MeterInfoStruct MeterInfo;
extern ConsumptionDataStruct ConsumptionData;
*/

void MqttConnect();
void MqttReadSendSensorData();
void MqttSetup();
void SerialEvent2();

WiFiClient espClient;
PubSubClient mqttclient(espClient);

Preferences preferences;
IPAddress IP;
WebServer MyWebServer(80);

MEPQueueStruct MEPQueue[MaxMEPBuffer];
byte MEPQueueNextIndex = 0;
byte MEPQueueSendIndex = 0;
unsigned long LastSentMillis = 0;
unsigned long LastReceiveMillis = 0;
boolean SentAwaitingReply = false;
boolean FirstRequestOk = false;
boolean GetConfigurationRequestsSent = false;
boolean APMode = false;
long UserLoginSession = random(LONG_MAX);
long SecretLoginSession = random(LONG_MAX);
char wifi_ssid[33] = "";
char wifi_password[65] = "";
char user_login[33] = "";
char user_password[65] = "";
char mep_key[21] = "";

const char* deviceId = "ESP32-MEP-Dabbler"; // CAN BE REMOVED
bool mqtt_enable = false;
char mqtt_topic[25];
char mqtt_server[15];
char mqtt_user[33];
char mqtt_password[65];
int mqtt_connection_state;
String mqtt_connection_state_text = "";

extern MeterInfoStruct MeterInfo;
extern ConsumptionDataStruct ConsumptionData;

const char* host = "esp32-mep";
const unsigned long WifiBootConnectTimeoutMillis = 30000;
const unsigned long WifiReconnectIntervalMillis = 60000;
uint32_t previousMillis;
unsigned long LastWiFiReconnectAttemptMillis = 0;
boolean WiFiWasConnected = false;
byte InputBuffer[MaxMEPReplyLength];
unsigned long InputBufferLength = 0;

#ifdef ARDUINO_ESP32C3_DEV
  // uStepper Rev1.0
  EspSoftwareSerial::UART Serial2;
#endif

bool PreferencesOk(void) {
  return(preferences.getString(host,"") == host);
}

bool IsEmptyCString(const char* value) {
  return(value == NULL || value[0] == '\0');
}

void BeginConfiguredWiFi(void) {
  if(IsEmptyCString(wifi_ssid)) {
    Serial.println("No WiFi SSID configured; skipping STA connect");
    return;
  }

  WiFi.mode(APMode ? WIFI_AP_STA : WIFI_STA);
  LastWiFiReconnectAttemptMillis = millis();
  Serial.printf("Connecting to WiFi SSID '%s'\r\n", wifi_ssid);
  if(IsEmptyCString(wifi_password)) {
    WiFi.begin(wifi_ssid);
  }
  else {
    WiFi.begin(wifi_ssid,wifi_password);
  }
}

void StartRecoveryAP(void) {
  if(APMode) {
    return;
  }

  Serial.print("Setting up AP (Access Point) ");
  Serial.println(host);
  WiFi.mode(IsEmptyCString(wifi_ssid) ? WIFI_AP : WIFI_AP_STA);
  WiFi.softAP(host, "12345678"); // TO-DO: Brug host + måler SN som SSID og måler SN som password

  IP = WiFi.softAPIP();
  Serial.print("AP IP address: ");
  Serial.println(IP);
  UserLoginSession = SecretLoginSession; // We are always authenticated in AP mode
  APMode = true;
}

void HandleWiFiConnected(void) {
  IPAddress NewIP = WiFi.localIP();
  if((!WiFiWasConnected) || (IP != NewIP)) {
    IP = NewIP;
    Serial.println("");
    Serial.print("Connected to ");
    Serial.println(wifi_ssid);
    Serial.print("IP address: ");
    Serial.println(IP);
  }

  if(APMode) {
    Serial.println("Configured WiFi is available again; stopping recovery AP");
    WiFi.softAPdisconnect(true);
    APMode = false;
  }

  WiFiWasConnected = true;
}

void MaintainWiFiConnection(void) {
  if(IsEmptyCString(wifi_ssid)) {
    StartRecoveryAP();
    return;
  }

  if(WiFi.status() == WL_CONNECTED) {
    HandleWiFiConnected();
    return;
  }

  if(WiFiWasConnected) {
    Serial.println("Disconnected from WIFI access point; reconnecting in background");
    WiFiWasConnected = false;
  }

  if((millis() < LastWiFiReconnectAttemptMillis) ||
     (millis() - LastWiFiReconnectAttemptMillis >= WifiReconnectIntervalMillis)) {
    BeginConfiguredWiFi();
  }
}

void InitializePreferences(void) {
  preferences.end();
  nvs_flash_erase();
  nvs_flash_init();
  preferences.begin(host, false); 
  preferences.putString(host, host);
}

/* setup function */
void setup(void) {
  Serial.begin(115200);
  
  #ifdef ARDUINO_ESP32_DEV
    Serial2.begin(9600);  
  #endif

  #ifdef ARDUINO_ESP32C3_DEV
    Serial2.begin(9600, SWSERIAL_8N1, RXD1_PIN, TXD1_PIN);
  #endif

  #ifdef FAIL_SAFE_PIN 
    pinMode(FAIL_SAFE_PIN, INPUT_PULLDOWN);
  #endif

  #ifdef DISABLE_AP_MODE_PIN 
    pinMode(DISABLE_AP_MODE_PIN, INPUT_PULLDOWN);
  #endif

  #ifdef CLEAR_CONFIG_PIN   
    pinMode(CLEAR_CONFIG_PIN, INPUT_PULLDOWN);
  #endif

  randomSeed(analogRead(0)); // Should be before WiFI to prevent "__analogRead(): GPIO0: ESP_ERR_TIMEOUT: ADC2 is in use by Wi-Fi."

  // Preferences
  preferences.begin(host, false); 
  if(PreferencesOk()) {
    Serial.println("Preferences are valid");   
  }
  else {
    InitializePreferences();
    Serial.println("Preferences initialized");
  }

  // Get preferences
  preferences.getString("wifi_ssid","").toCharArray(wifi_ssid,sizeof(wifi_ssid));
  preferences.getString("wifi_password","").toCharArray(wifi_password,sizeof(wifi_password));
  preferences.getString("user_login","mep").toCharArray(user_login,sizeof(user_login));
  preferences.getString("user_password","").toCharArray(user_password,sizeof(user_password));
  mqtt_enable = preferences.getBool("mqtt_enable",false);
  preferences.getString("mqtt_topic","").toCharArray(mqtt_topic,sizeof(mqtt_topic));
  preferences.getString("mqtt_server","").toCharArray(mqtt_server,sizeof(mqtt_server));
  preferences.getString("mqtt_user","").toCharArray(mqtt_user,sizeof(mqtt_user));
  preferences.getString("mqtt_password","").toCharArray(mqtt_password,sizeof(mqtt_password));
  preferences.getString("mep_key","0000000000000000000000000000000000000000").toCharArray(mep_key,sizeof(mep_key));

  if(String(mep_key) == "") 
  {
    String("0000000000000000000000000000000000000000").toCharArray(mep_key,sizeof(mep_key));
  }

  if(String(user_password) == "") {
    UserLoginSession = SecretLoginSession; // We are always authenticated if no user-login/password is setup
  }

  // Connect to WiFi network
  Serial.printf("wifi_ssid: '%s'\r\nwifi_pwd: [configured=%s]\r\n",wifi_ssid,IsEmptyCString(wifi_password) ? "no" : "yes");
  Serial.printf("user_login: '%s'\r\nuser_pwd: [configured=%s]\r\n",user_login,IsEmptyCString(user_password) ? "no" : "yes");
  Serial.printf("mep_key: [configured=%s]\r\n",IsEmptyCString(mep_key) ? "no" : "yes");
  Serial.printf("mqtt_enable: %d\r\nmqtt_server: %s\r\n", mqtt_enable,mqtt_server);
  Serial.printf("mqtt_user: %s\r\nmqtt_pw: [configured=%s]\r\n", mqtt_user, IsEmptyCString(mqtt_password) ? "no" : "yes");

  BeginConfiguredWiFi();
  Serial.println("");
  
  // Wait briefly at boot for configured WiFi; if it is unavailable, start AP+STA and keep retrying in loop().
  previousMillis = millis();
  while ((!IsEmptyCString(wifi_ssid)) && (WiFi.status() != WL_CONNECTED)) {
    delay(500);
    Serial.print(".");
    
    if(millis()-previousMillis > WifiBootConnectTimeoutMillis) {
      StartRecoveryAP();
      break;
    }
  }

  if(IsEmptyCString(wifi_ssid)) {
    StartRecoveryAP();
  }
  else if(WiFi.status() == WL_CONNECTED)
  {
    HandleWiFiConnected();
  }
   
  /*use mdns for host name resolution*/
  if (!MDNS.begin(host)) { //http://<host>.local
    Serial.println("Error setting up MDNS responder!");
  }
  else {
    Serial.println("mDNS responder started");
  }

  SetupRecoveryWebPages();
  SetupWebPages();
  MyWebServer.begin();

  SPIFFS.begin(true); // true=format if we cannot mount
  RS3232Enable(true);
  delay(1000);
  MEPEnable(true);
  delay(1000);
  SerialEvent2();
  InputBufferLength = 0;

  // Get started by requesting the UTC Clock
  if(String(mep_key) == "00000000000000000000") {
    Serial.println("No MEP key set, disabling MEP communication until next reboot...");
  }
  else {
    queueRequest("300034" + MaxMEPReplyLengthAsHex(),mep_key,MEPQueue,&MEPQueueNextIndex,None); // BT52: UTC Clock
  }

  if(mqtt_enable) {
    MqttSetup();
  }
}

void SerialEvent2() {
  while(Serial2.available() && InputBufferLength < MaxMEPReplyLength) {
    InputBuffer[InputBufferLength] = (byte)Serial2.read();
    //Serial.printf("Received character code: %i\r\n",InputBuffer[InputBufferLength]);
    InputBufferLength++;
    LastReceiveMillis = millis();
  }
}

void loop(void) {
  byte j;

  MaintainWiFiConnection();

  if(mqtt_enable) {
    static unsigned long LastMQTTSentMillis = 0;
    if(WiFi.status() != WL_CONNECTED) {
      if(mqttclient.connected()) {
        mqttclient.disconnect();
      }
      mqtt_connection_state_text = "Waiting for WiFi";
      LastMQTTSentMillis = millis();
    }
    else {
      mqttclient.loop();
      if(millis() - LastMQTTSentMillis > 10000) {
        mqtt_connection_state = mqttclient.state(); // getting connection state every 10 seconds
        //make MQTT status readable
        if (mqtt_connection_state == 0) {
          mqtt_connection_state_text = "Connected";
        } else if (mqtt_connection_state == 1)  {
          mqtt_connection_state_text = "Wrong MQTT protocol version";
        } else if (mqtt_connection_state == 2)  {
          mqtt_connection_state_text = "Bad client ID";
        } else if (mqtt_connection_state == 3)  {
          mqtt_connection_state_text = "Server cant accept connection";
        } else if (mqtt_connection_state == 4)  {
          mqtt_connection_state_text = "User/pass rejected";
        } else if (mqtt_connection_state == 5)  {
          mqtt_connection_state_text = "Not authed";
        } else if (mqtt_connection_state == -4)  {
          mqtt_connection_state_text = "Server not responding";
        } else if (mqtt_connection_state == -3)  {
          mqtt_connection_state_text = "Connection broken";
        } else if (mqtt_connection_state == -2)  {
          mqtt_connection_state_text = "Network failed";
        } else if (mqtt_connection_state == -1)  {
          mqtt_connection_state_text = "Disconnected cleanly";
        } else {
          mqtt_connection_state_text = "Hakuna?";
        }

        if (!mqttclient.connected()) { // if disconnected
          MqttConnect(); // reconnect
          LastMQTTSentMillis=millis();
        } else {
          MqttReadSendSensorData();
          LastMQTTSentMillis=millis();
        }
      }
    }
  }

  // Run web server
  MyWebServer.handleClient();

  // Receiving packages from meter

  // Timeout waiting for answer from meter
  if(millis() < LastSentMillis) {
    LastSentMillis = millis();
  }
  if(SentAwaitingReply) {

    if(millis() - LastSentMillis > 10000) {
      MEPEnable(false);
      RS3232Enable(false);
      Serial.printf("RS3232 reset 1/2. Dropping buffer with this contents:\r\n");
      dumpByteArray(InputBuffer,InputBufferLength);       
      InputBufferLength = 0;
      SentAwaitingReply = false;
      delay(1000);
      RS3232Enable(true);
      delay(1000);
      MEPEnable(true);
      delay(1000);
      SerialEvent2();
      Serial.printf("RS3232 reset 2/2. Dropping buffer with this contents:\r\n");
      dumpByteArray(InputBuffer,InputBufferLength);       
      InputBufferLength = 0;
    }
  }
 
  SerialEvent2();
  if(InputBufferLength > 0) {
    if(PackageIsValid(InputBuffer,InputBufferLength))
    {
      HandleAlertSequence(InputBuffer,&InputBufferLength,mep_key,MEPQueue,&MEPQueueNextIndex);

      if(InputBufferLength >= MaxMEPReplyLength) {
        queueResponseWithNoRequest(InputBuffer,InputBufferLength,MEPQueue,&MEPQueueNextIndex);
        Serial.printf("Error: Input buffer overflow. InputBufferLength: %i Dropping buffer with this contents:\r\n",InputBufferLength);
        dumpByteArray(InputBuffer,InputBufferLength);       
        InputBufferLength = 0;
      }

      if(InputBufferLength > 0)
      {
        if(!SentAwaitingReply)
        {
          queueResponseWithNoRequest(InputBuffer,InputBufferLength,MEPQueue,&MEPQueueNextIndex);
          Serial.printf("Error: InputBufferLength: %i, got this reply from the meter, but did not expect one:\r\n",InputBufferLength);
          dumpByteArray(InputBuffer,InputBufferLength);       
          InputBufferLength = 0;
        }
        else
        {
          MEPQueue[MEPQueueSendIndex].ReplyLength = GetPackageLength(InputBuffer);
          memcpy(MEPQueue[MEPQueueSendIndex].Reply,InputBuffer,MEPQueue[MEPQueueSendIndex].ReplyLength);
          memcpy(InputBuffer,InputBuffer+MEPQueue[MEPQueueSendIndex].ReplyLength,InputBufferLength-MEPQueue[MEPQueueSendIndex].ReplyLength);
          InputBufferLength -= MEPQueue[MEPQueueSendIndex].ReplyLength;
  
          HandleInvalidSequenceNumber(mep_key,MEPQueue,MEPQueueSendIndex,&MEPQueueNextIndex);
  
          Serial.printf("Saved request response at index %i\r\n",MEPQueueSendIndex);

          if(!GetConfigurationRequestsSent)
          {
            if(!FirstRequestOk) // Read UTC clock is first request (queued in Setup)
            {
              FirstRequestOk = (MEPQueue[MEPQueueSendIndex].Reply[2] == 0x00);
            }
            
            if(FirstRequestOk)
            {
              // Read the meter configs we need to decode other requests
              queueRequest("300001" + MaxMEPReplyLengthAsHex(),mep_key,MEPQueue,&MEPQueueNextIndex,None); // BT01: General Manufacturer Information
              queueRequest("300015" + MaxMEPReplyLengthAsHex(),mep_key,MEPQueue,&MEPQueueNextIndex,None); // BT21: Actual Register
              queueRequest("300803" + MaxMEPReplyLengthAsHex(),mep_key,MEPQueue,&MEPQueueNextIndex,None); // ET03: Utility Information
              queueRequest("30080B" + MaxMEPReplyLengthAsHex(),mep_key,MEPQueue,&MEPQueueNextIndex,None); // ET11: MFG Dimension Table
              queueRequest("30080D" + MaxMEPReplyLengthAsHex(),mep_key,MEPQueue,&MEPQueueNextIndex,None); // ET13: MEP/M-Bus Device Configuration
              queueRequest("300832" + MaxMEPReplyLengthAsHex(),mep_key,MEPQueue,&MEPQueueNextIndex,None); // ET50: MEP Inbound Data Space
              GetConfigurationRequestsSent = true;
            }
          }

          if(FirstRequestOk)
            ReplyData2String(MEPQueue,MEPQueueSendIndex,true);
          
          HandleNextAction(mep_key,MEPQueue,MEPQueueSendIndex,&MEPQueueNextIndex);
          
          SentAwaitingReply = false;
          
          IncreaseMEPQueueIndex(&MEPQueueSendIndex);
        }
      }
    }
    else {
      if((!SentAwaitingReply) && (millis()-LastReceiveMillis > 100)) {
        Serial.printf("Error: InputBufferLength: %i, got this garbage from the meter, but did not expect a package:\r\n",InputBufferLength);
        dumpByteArray(InputBuffer,InputBufferLength);       
        InputBufferLength = 0;
      }
    }
  }

  // Sending packages to meter
  if(!SentAwaitingReply)
  {
    j = 0;
    while((MEPQueue[MEPQueueSendIndex].ReplyLength > 0) && (j <= MaxMEPBuffer)) // (MEPQueue[MEPQueueSendIndex].RequestLength == 0) && 
    {
      IncreaseMEPQueueIndex(&MEPQueueSendIndex);
      j++;
    }
    if((MEPQueue[MEPQueueSendIndex].RequestLength > 0) && (MEPQueue[MEPQueueSendIndex].ReplyLength == 0)) {
      if(MEPQueue[MEPQueueSendIndex].SendAttempts >= MaxSendAttempts) {
        Serial.printf("Giving up on reqest at index %i - too may retries\r\n");
        delay(1000);
        ESP.restart(); // Don't know what else to attempt?
      }
      else
      {
        MEPQueue[MEPQueueSendIndex].SendAttempts++;
        Serial.printf("Transmitting request at index %i (attempt %i)\r\n",MEPQueueSendIndex,MEPQueue[MEPQueueSendIndex].SendAttempts);
        for(unsigned long i = 0; i < MEPQueue[MEPQueueSendIndex].RequestLength; i++) {
          Serial2.write((byte)MEPQueue[MEPQueueSendIndex].Request[i]);
        }    
        LastSentMillis = millis();
        SentAwaitingReply = true;
      }
    }
    else
    {
      if(millis()-LastSentMillis > 2000) {
        if(FirstRequestOk)
        {
          // Update consumption data
          
          // 2024-03-28 Bugfix: Apparently this full read does not work on all meters, but the partial read is confirmed to work on both Gen.3 and 4 meters
          // Thanks to Reto / info@makerspace-reinach.ch for this contribution!
          //queueRequest("300017" + MaxMEPReplyLengthAsHex(),mep_key,MEPQueue,&MEPQueueNextIndex,None);
          queueRequest("3F0017000000000D", mep_key, MEPQueue, &MEPQueueNextIndex, None);

          queueRequest("30001C" + MaxMEPReplyLengthAsHex(),mep_key,MEPQueue,&MEPQueueNextIndex,None);
        }
      }
    }
  }
}

void MqttSetup() {
  mqttclient.setServer(mqtt_server, 1883);
  mqttclient.setSocketTimeout(2);
  MqttConnect();

}

void MqttConnect() {
  if(WiFi.status() != WL_CONNECTED) {
    mqtt_connection_state_text = "Waiting for WiFi";
    return;
  }

  if (!mqttclient.connected()) {
    bool mqttConnectResult=false;
    Serial.print("Reconnecting to MQTT broker... ");
    Serial.printf("mqtt_user: '%s'\r\n",mqtt_user);
    String localMqttUser = String(mqtt_user);
    localMqttUser.trim(); //remove spaces
    
    char will_topic[100];
    snprintf(will_topic, sizeof(will_topic), "%s/lwt", mqtt_topic);
    if (localMqttUser.isEmpty())
    {
      Serial.printf("mqtt connect without credentials\r\n");
      mqttConnectResult = mqttclient.connect(deviceId, NULL, NULL, will_topic, 0, true, "Offline");
    }
    else
    {
      Serial.printf("mqtt connect with credentials\r\n");
      mqttConnectResult = mqttclient.connect(deviceId, mqtt_user, mqtt_password, will_topic, 0, true, "Offline");
    }

    if (mqttConnectResult) {
      Serial.println("connected............ OK!"); //debug code can be removed?
      mqttclient.publish(will_topic, "Online", true);
    } else {
      Serial.print("failed, rc=");
      Serial.print(mqttclient.state());
      Serial.print(mqtt_connection_state_text);
      Serial.println(" trying again in next loop");
    }
    
  }
}

void MqttReadSendSensorData() {
  
  char mqtt_topic_data[100];
  char mqtt_payload_data[300];

  Serial.printf("Is connected to mqtt: %d\r\n", mqttclient.connected());

  snprintf(mqtt_topic_data, sizeof(mqtt_topic_data), "%s/sensors/mydatajson", mqtt_topic); //CREATE TOPIC FOR CURRENT DEVICENAME (Can use another variable than deviceId, thats already in use in program)
  snprintf(mqtt_payload_data, sizeof(mqtt_payload_data), "{\
\"L1_RMS_A\":%lu,\"L2_RMS_A\":%lu,\"L3_RMS_A\":%lu,\
\"L1_RMS_V\":%lu,\"L2_RMS_V\":%lu,\"L3_RMS_V\":%lu,\
\"L1_PF_Fac\":%lu,\"L2_PF_Fac\":%lu,\"L3_PF_Fac\":%lu,\
\"ExportReactive_VAr\":%lu,\"ImportReactive_VAr\":%lu\
}",\
      ConsumptionData.BT28_RMS_mA_L1, ConsumptionData.BT28_RMS_mA_L2, ConsumptionData.BT28_RMS_mA_L3,
      ConsumptionData.BT28_RMS_mV_L1, ConsumptionData.BT28_RMS_mV_L2, ConsumptionData.BT28_RMS_mV_L3,
      ConsumptionData.BT28_PowerFactor_Fac_L1, ConsumptionData.BT28_PowerFactor_Fac_L2, ConsumptionData.BT28_PowerFactor_Fac_L3,
      ConsumptionData.BT28_ExportReactive_VAr, ConsumptionData.BT28_ImportReactive_VAr
  );

  Serial.printf("Is connected to mqtt: %d\r\n", mqttclient.connected());
  Serial.printf("mqtt publish topic: %s (%u bytes)\r\n", mqtt_topic_data, strlen(mqtt_payload_data));

  if (mqttclient.publish(mqtt_topic_data, mqtt_payload_data)) {
    Serial.printf("Sent OK\r\n");
  }
  else {
        Serial.printf("Sent NOK\r\n");
  }

  snprintf(mqtt_topic_data, sizeof(mqtt_topic_data), "%s/meterConsumptionTotal/mydatajson", mqtt_topic); //CREATE TOPIC FOR CURRENT DEVICENAME (Can use another variable than deviceId, thats already in use in program)
  snprintf(mqtt_payload_data, sizeof(mqtt_payload_data), "{\
\"Fwd_Act_Wh\":%lu,\"Rev_Act_Wh\":%lu\
}",\
      ConsumptionData.BT23_Fwd_Act_Wh, ConsumptionData.BT23_Rev_Act_Wh
  );

  Serial.printf("mqtt publish topic: %s (%u bytes)\r\n", mqtt_topic_data, strlen(mqtt_payload_data));
  if (mqttclient.publish(mqtt_topic_data, mqtt_payload_data)) {
    Serial.printf("Sent OK\r\n");
  }
  else {
        Serial.printf("Sent NOK\r\n");
  }

  snprintf(mqtt_topic_data, sizeof(mqtt_topic_data), "%s/meterConsumptionFwd/mydatajson", mqtt_topic); //CREATE TOPIC FOR CURRENT DEVICENAME (Can use another variable than deviceId, thats already in use in program)
  snprintf(mqtt_payload_data, sizeof(mqtt_payload_data), "{\
\"Fwd_W\":%lu,\
\"Fwd_Avg_W\":%lu,\
\"L1_Fwd_W\":%lu,\"L2_Fwd_W\":%lu,\"L3_Fwd_W\":%lu,\
\"L1_Fwd_Avg_W\":%lu,\"L2_Fwd_Avg_W\":%lu,\"L3_Fwd_Avg_W\":%lu\
}",\
  ConsumptionData.BT28_Fwd_W,
  ConsumptionData.BT28_Fwd_Avg_W,
  ConsumptionData.BT28_Fwd_W_L1, ConsumptionData.BT28_Fwd_W_L2, ConsumptionData.BT28_Fwd_W_L3,
  ConsumptionData.BT28_Fwd_Avg_W_L1, ConsumptionData.BT28_Fwd_Avg_W_L2, ConsumptionData.BT28_Fwd_Avg_W_L3
  );

  Serial.printf("mqtt publish topic: %s (%u bytes)\r\n", mqtt_topic_data, strlen(mqtt_payload_data));
  if (mqttclient.publish(mqtt_topic_data, mqtt_payload_data)) {
    Serial.printf("Sent OK\r\n");
  }
  else {
        Serial.printf("Sent NOK\r\n");
  }

  snprintf(mqtt_topic_data, sizeof(mqtt_topic_data), "%s/meterConsumptionRev/mydatajson", mqtt_topic); //CREATE TOPIC FOR CURRENT DEVICENAME (Can use another variable than deviceId, thats already in use in program)
  snprintf(mqtt_payload_data, sizeof(mqtt_payload_data), "{\
\"Rev_W\":%lu,\
\"Rev_Avg_W\":%lu,\
\"L1_Rev_W\":%lu,\"L2_Rev_W\":%lu,\"L3_Rev_W\":%lu,\
\"L1_Rev_Avg_W\":%lu,\"L2_Rev_Avg_W\":%lu,\"L3_Rev_Avg_W\":%lu\
}",\
  ConsumptionData.BT28_Rev_W,
  ConsumptionData.BT28_Rev_Avg_W,
  ConsumptionData.BT28_Rev_W_L1, ConsumptionData.BT28_Rev_W_L2, ConsumptionData.BT28_Rev_W_L3,
  ConsumptionData.BT28_Rev_Avg_W_L1, ConsumptionData.BT28_Rev_Avg_W_L2, ConsumptionData.BT28_Rev_Avg_W_L3
  );

  Serial.printf("mqtt publish topic: %s (%u bytes)\r\n", mqtt_topic_data, strlen(mqtt_payload_data));
  if (mqttclient.publish(mqtt_topic_data, mqtt_payload_data)) {
    Serial.printf("Sent OK\r\n");
  }
  else {
        Serial.printf("Sent NOK\r\n");
  }


  snprintf(mqtt_topic_data, sizeof(mqtt_topic_data), "%s/frequency/mydatajson", mqtt_topic); //CREATE TOPIC FOR CURRENT DEVICENAME (Can use another variable than deviceId, thats already in use in program)
  snprintf(mqtt_payload_data, sizeof(mqtt_payload_data), "{\
\"Freq_mHz\":%lu\
}",\
     ConsumptionData.BT28_Freq_mHz
  );

  Serial.printf("mqtt publish topic: %s (%u bytes)\r\n", mqtt_topic_data, strlen(mqtt_payload_data));
  if (mqttclient.publish(mqtt_topic_data, mqtt_payload_data)) {
    Serial.printf("Sent OK\r\n");
  }
  else {
        Serial.printf("Sent NOK\r\n");
  }


}
