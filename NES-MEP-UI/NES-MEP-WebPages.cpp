#include <Arduino.h>
#include "NES-MEP.h"
#include "SPIFFS.h"
#include <WebServer.h>
#include <Preferences.h>
#include <Update.h>
#include "NES-MEP-Tools.h"
#include "NES-MEP-WebPages.h"
#include "NES-MEP-RecoveryWebPages.h"
//#include "NES-MEP-MQTT.cpp"

const char compile_date[] = __DATE__ " " __TIME__;

extern IPAddress IP;
extern WebServer MyWebServer;
extern Preferences preferences;
extern long UserLoginSession;
extern long SecretLoginSession;
extern MEPQueueStruct MEPQueue[];
extern char wifi_ssid[];
extern char wifi_password[];
extern char user_login[];
extern char user_password[];
extern char mep_key[];

extern boolean mqtt_enable;
extern char mqtt_topic[];
extern char mqtt_server[];
extern char mqtt_user[];
extern char mqtt_password[];
extern int mqtt_connection_state;
extern String mqtt_connection_state_text;

extern byte MEPQueueNextIndex;
extern ConsumptionDataStruct ConsumptionData;
extern MeterInfoStruct MeterInfo;

String GetESP32DateTime(boolean JsonFormat)
{
  struct tm tm;
  const int maxWaitTime = 10;

  getLocalTime(&tm, maxWaitTime);
  return DateTime2String(tm.tm_year-100,tm.tm_mon+1,tm.tm_mday,tm.tm_hour,tm.tm_min,tm.tm_sec,tm.tm_wday+1,JsonFormat);
}

void HandleFileInclude(String *pageBuffer, String tag, String filename)
{
  File IncludeFile;
  if (pageBuffer->indexOf(tag) >= 0) {
    IncludeFile = SPIFFS.open(filename, FILE_READ);
    if (IncludeFile) {
      Serial.printf("Replacing tag %s with contents of file %s\r\n", tag.c_str(), filename.c_str());
      pageBuffer->replace(tag, IncludeFile.readString());
      IncludeFile.close();
    }
  }
}

void ReplaceTagIfPresent(String *pageBuffer, const char *tag, const String &value)
{
  if (pageBuffer->indexOf(tag) >= 0)
    pageBuffer->replace(tag, value);
}

void ReplaceTagIfPresent(String *pageBuffer, const char *tag, const char *value)
{
  if (pageBuffer->indexOf(tag) >= 0)
    pageBuffer->replace(tag, value);
}

void SendStaticFile(const char *filename, const char *contentType)
{
  File StaticFile = SPIFFS.open(filename, FILE_READ);
  if (!StaticFile)
  {
    MyWebServer.send(404);
    Serial.printf("Static file %s could not be opened. Returning 404\r\n", filename);
    return;
  }
  MyWebServer.streamFile(StaticFile, contentType);
  StaticFile.close();
}

String MEPQueue2HTML()
{
  String htmlBuffer = "";
  for (unsigned long i = 0; i < MaxMEPBuffer; i++)
  {
    htmlBuffer +=
      "<tr>"
      "<td>" + String(i) + "</td>"
      "<td>" + UnsignedLong2String(MEPQueue[i].Millis, true) + "</td>"
      "<td><small>" + bytesToHexString(MEPQueue[i].Request, MEPQueue[i].RequestLength, true) + "</small></td>"
      "<td>" + UnsignedLong2String(MEPQueue[i].SendAttempts, true) + "</td>"
      "<td><small>" + bytesToHexString(MEPQueue[i].Reply, MEPQueue[i].ReplyLength, true) + "</small></td>"
      "<td>" + ReplyPackageToMessage(MEPQueue, i) + "</td>"
      "<td>" + UnsignedLong2String(MEPQueue[i].NextAction, true) + "</td>"
      "</tr>";
  }
  return htmlBuffer;
}

void RedirectWebRequest(String URL)
{
  long RedirectLoginSession = (URL == "/loginIndex") ? 0 : UserLoginSession;
  MyWebServer.sendHeader("Connection", "close");
  MyWebServer.send(200, "text/html", "<meta http-equiv='refresh' content='0; URL="+URL+"?LoginSession="+String(RedirectLoginSession)+"'/>");
}

void HandleGetDashDataWS()
{
  const char json[] PROGMEM = "{\"ESP_SW\":\"ESP32 MEP\",\"ESP_SW_By\":\"dabbler.dk\",\"ESP_SW_Version\":\"%s\",\"Meter_Manufacturer\":\"%s\",\"Meter_Model\":\"%s\",\"Meter_SW_Version\":\"%i.%i\",\"Utility_SN\":\"%s\",\"CurrentDateTimeString\":\"%s\",\"CurrentDateTime\":\"%s\",\"Fwd_Act_Wh\":%lu,\"Rev_Act_Wh\":%lu,\"Fwd_W\":%lu,\"Rev_W\":%lu,\"Freq_mHz\":%lu,\"L1_RMS_A\":%lu,\"L2_RMS_A\":%lu,\"L3_RMS_A\":%lu,\"L1_RMS_V\":%lu,\"L2_RMS_V\":%lu,\"L3_RMS_V\":%lu,\"L1_Fwd_W\":%lu,\"L2_Fwd_W\":%lu,\"L3_Fwd_W\":%lu,\"L1_Rev_W\":%lu,\"L2_Rev_W\":%lu,\"L3_Rev_W\":%lu,\"Fwd_Avg_W\":%lu,\"Rev_Avg_W\":%lu,\"L1_Fwd_Avg_W\":%lu,\"L2_Fwd_Avg_W\":%lu,\"L3_Fwd_Avg_W\":%lu,\"L1_Rev_Avg_W\":%lu,\"L2_Rev_Avg_W\":%lu,\"L3_Rev_Avg_W\":%lu}";
  char pageBuffer[1536];
  String currentDateTimeString = GetESP32DateTime(false);
  String currentDateTimeJson = GetESP32DateTime(true);
  
  snprintf_P(pageBuffer, sizeof(pageBuffer), json,
          compile_date,
          MeterInfo.BT01_Manufacturer,
          MeterInfo.BT01_Model,
          MeterInfo.BT01_MainFirmwareVersionNumber,
          MeterInfo.BT01_FirmwareRevisionNumber,
          MeterInfo.ET03_UtilitySerialNumber,
          currentDateTimeString.c_str(),
          currentDateTimeJson.c_str(),
          ConsumptionData.BT23_Fwd_Act_Wh,ConsumptionData.BT23_Rev_Act_Wh,
          ConsumptionData.BT28_Fwd_W,ConsumptionData.BT28_Rev_W,
          ConsumptionData.BT28_Freq_mHz,
          ConsumptionData.BT28_RMS_mA_L1,ConsumptionData.BT28_RMS_mA_L2,ConsumptionData.BT28_RMS_mA_L3,
          ConsumptionData.BT28_RMS_mV_L1,ConsumptionData.BT28_RMS_mV_L2,ConsumptionData.BT28_RMS_mV_L3,
          ConsumptionData.BT28_Fwd_W_L1,ConsumptionData.BT28_Fwd_W_L2,ConsumptionData.BT28_Fwd_W_L3,
          ConsumptionData.BT28_Rev_W_L1,ConsumptionData.BT28_Rev_W_L2,ConsumptionData.BT28_Rev_W_L3,
          ConsumptionData.BT28_Fwd_Avg_W,ConsumptionData.BT28_Rev_Avg_W,
          ConsumptionData.BT28_Fwd_Avg_W_L1,ConsumptionData.BT28_Fwd_Avg_W_L2,ConsumptionData.BT28_Fwd_Avg_W_L3,
          ConsumptionData.BT28_Rev_Avg_W_L1,ConsumptionData.BT28_Rev_Avg_W_L2,ConsumptionData.BT28_Rev_Avg_W_L3);
  MyWebServer.send(200, "application/json", pageBuffer);
  Serial.printf("Serving web request: GetDashDataWS with Fwd_Act_Wh=%lu and Rev_Act_Wh=%lu\r\n",ConsumptionData.BT23_Fwd_Act_Wh,ConsumptionData.BT23_Rev_Act_Wh);
}

boolean CheckLogin()
{
  if (MyWebServer.arg("LoginSession") == String(SecretLoginSession))
    return true;

  RedirectWebRequest("/loginIndex");
  return false;
}

void HandleWebRequest(String URL, String Filename, String ContentType, boolean VerifyLogin)
{
  String pageBuffer;
  File WebFile;
  MyWebServer.sendHeader("Connection", "close");
  if (VerifyLogin && !CheckLogin())
    return;

  if (!SPIFFS.exists(Filename))
  {
    MyWebServer.send(404);
    Serial.printf("File %s was not found. Returning 404 as response to %s\r\n", Filename.c_str(), URL.c_str());
    return;
  }

  WebFile = SPIFFS.open(Filename, FILE_READ);
  if (WebFile)
  {
    pageBuffer.reserve(WebFile.size() + 1024);
    pageBuffer = WebFile.readString();
    WebFile.close();
    HandleFileInclude(&pageBuffer, "###FILE:/menu-include.html###", "/www_menu-include.html");
    ReplaceTagIfPresent(&pageBuffer, "###CurDateTime###", GetESP32DateTime(false));
    if (pageBuffer.indexOf("###MEPQueue###") >= 0)
      pageBuffer.replace("###MEPQueue###", MEPQueue2HTML());
    long PageLoginSession = 0;
    if (VerifyLogin || (MyWebServer.arg("LoginSession") == String(SecretLoginSession)))
      PageLoginSession = UserLoginSession;
    ReplaceTagIfPresent(&pageBuffer, "###LoginSession###", String(PageLoginSession));
    ReplaceTagIfPresent(&pageBuffer, "###IP###", IP.toString());
    ReplaceTagIfPresent(&pageBuffer, "###Version###", String(compile_date));
    ReplaceTagIfPresent(&pageBuffer, "###wifi_ssid###", wifi_ssid);
    ReplaceTagIfPresent(&pageBuffer, "###wifi_pwd###", "");
    ReplaceTagIfPresent(&pageBuffer, "###user_login###", user_login);
    ReplaceTagIfPresent(&pageBuffer, "###user_pwd###", "");
    ReplaceTagIfPresent(&pageBuffer, "###mep_key###", "");
    ReplaceTagIfPresent(&pageBuffer, "###mqtt_enable###", String(mqtt_enable));
    ReplaceTagIfPresent(&pageBuffer, "###mqtt_connection_state_text###", mqtt_connection_state_text);
    ReplaceTagIfPresent(&pageBuffer, "###mqtt_topic###", mqtt_topic);
    ReplaceTagIfPresent(&pageBuffer, "###mqtt_server###", mqtt_server);
    ReplaceTagIfPresent(&pageBuffer, "###mqtt_user###", mqtt_user);
    ReplaceTagIfPresent(&pageBuffer, "###mqtt_password###", "");
    ReplaceTagIfPresent(&pageBuffer, "###MaxMEPReplyLengthAsHex###", MaxMEPReplyLengthAsHex());
    MyWebServer.send(200, ContentType, pageBuffer);
    Serial.printf("File %s sent as response to %s\r\n", Filename.c_str(), URL.c_str());
  }
  else
  {
    MyWebServer.send(404);
    Serial.printf("File %s could not be opened. Returning 404 as response to %s\r\n", Filename.c_str(), URL.c_str());
  }
}

void SendMEPRequest(String PredefinedMEPPackage, String RawMEPPackage)
{
  if((PredefinedMEPPackage == "") || (PredefinedMEPPackage == "None"))
  {
    if (RawMEPPackage != "")
    {
      Serial.printf("Send raw MEP request: %s\r\n",RawMEPPackage.c_str());
      queueRequest(RawMEPPackage,mep_key,MEPQueue,&MEPQueueNextIndex,None);
    }
  }
  else
  {
    Serial.printf("Send predefined MEP request: %s\r\n",PredefinedMEPPackage.c_str());
    queueRequest(PredefinedMEPPackage,mep_key,MEPQueue,&MEPQueueNextIndex,None);
  }
}

boolean HandleLogin(String Login, String Password)
{
  boolean LoggedIn;
  if(((Login == String(wifi_ssid))  && (Password == String(wifi_password))) ||
     ((Login == String(user_login)) && (Password == String(user_password))) ||
     (String(user_password) == ""))
  {
    SecretLoginSession = random(LONG_MAX);
    UserLoginSession = SecretLoginSession;
    Serial.printf("Login successfull:\r\n");
    LoggedIn = true;
  }
  else
  {
    Serial.printf("Login FAILED with this info.:\r\n");
    LoggedIn = false;
  }
  Serial.printf("Login: '%s'\r\n",Login.c_str());
  Serial.printf("Password: [provided=%s]\r\n",Password.length() > 0 ? "yes" : "no");
  return LoggedIn;
}
// MQTT TEST IMPLEMENTATION
//void StoreNewConfig(String ssid, String pwd, String userlogin, String userpwd, String mepkey)
void StoreNewConfig(String ssid, String pwd, String userlogin, String userpwd, String mepkey, boolean mqttenable, String mqtttopic, String mqttserver, String mqttuser, String mqttpassword)
// MQTT TEST IMPLEMENTATION END
{
  
  Serial.printf("Storing new config in preferences:\r\n");
  Serial.printf("SSID: %s\r\n",ssid.c_str());
  Serial.printf("Password: [configured=%s]\r\n",pwd.length() > 0 ? "updated" : "unchanged");
  preferences.putString("wifi_ssid",ssid);
  if (pwd.length() > 0)
    preferences.putString("wifi_password",pwd);
  
  Serial.printf("User login: %s\r\n",userlogin.c_str());
  Serial.printf("User Password: [configured=%s]\r\n",userpwd.length() > 0 ? "updated" : "unchanged");
  preferences.putString("user_login",userlogin);
  if (userpwd.length() > 0)
    preferences.putString("user_password",userpwd);
  Serial.printf("Mqtt_enable %d\r\n",mqttenable);
  Serial.printf("Mqtt server: %s\r\n",mqtttopic.c_str());
  Serial.printf("Mqtt server: %s\r\n",mqttserver.c_str());
  Serial.printf("Mqtt user: %s\r\n",mqttuser.c_str());
  Serial.printf("Mqtt password: [configured=%s]\r\n",mqttpassword.length() > 0 ? "updated" : "unchanged");
  preferences.putBool("mqtt_enable",mqttenable);
  preferences.putString("mqtt_topic",mqtttopic);
  preferences.putString("mqtt_server",mqttserver);
  preferences.putString("mqtt_user",mqttuser);
  if (mqttpassword.length() > 0)
    preferences.putString("mqtt_password",mqttpassword);
  Serial.printf("MEP Key: [configured=%s]\r\n",mepkey.length() > 0 ? "updated" : "unchanged");
  if (mepkey.length() > 0)
    preferences.putString("mep_key",mepkey);
}

void SetupWebPages()
{
  // SPIFFS pages that does not require authorization
  MyWebServer.on("/style.css",                 HTTP_GET,  []() {
    SendStaticFile("/www_style.css", "text/css");
  });
  MyWebServer.on("/sevenSeg.js",               HTTP_GET,  []() {
    SendStaticFile("/www_sevenSeg.js", "text/javascript");
  });
  MyWebServer.on("/loginIndex",                HTTP_GET,  []() {
    SecretLoginSession = random(LONG_MAX);
    HandleWebRequest("/loginIndex", "/www_loginIndex.html",  "text/html", false);
  });
  MyWebServer.on("/dashIndex",                 HTTP_GET,  []() {
    HandleWebRequest("/",           "/www_dashIndex.html",    "text/html", false);
  });
  MyWebServer.on("/d",                         HTTP_GET,  []() {
    HandleWebRequest("/d",          "/www_dashIndex.html",    "text/html", false);
  });
  MyWebServer.on("/demoIndex",                 HTTP_GET,  []() {
    HandleWebRequest("/demoIndex",  "/www_dashIndex.html",    "text/html", false);
  });
  MyWebServer.on("/getDashDataWS",             HTTP_GET,  []() {
    HandleGetDashDataWS();
  });

  // Simple SPIFFS pages that requires authorization and only return pages (no parameters)
  MyWebServer.on("/",                          HTTP_GET,  []() {
    HandleWebRequest("/",           "/www_homeIndex.html",   "text/html", true);
  });
  MyWebServer.on("/setupIndex",                HTTP_GET,  []() {
    HandleWebRequest("/",           "/www_setupIndex.html",  "text/html", true);
  });
  MyWebServer.on("/otaIndex",                  HTTP_GET,  []() {
    HandleWebRequest("/",           "/www_otaIndex.html",    "text/html", true);
  });

  // Actions that does NOT require authorization
  
  MyWebServer.on("/infoMqtt",                HTTP_GET,  []() {
    HandleWebRequest("/",           "/www_infoMqtt.html",  "text/html", false);
  });
  MyWebServer.on("/Login",                     HTTP_POST, []() {
    if(HandleLogin(MyWebServer.arg("login"),MyWebServer.arg("pwd")))
      RedirectWebRequest("/");
    else
      RedirectWebRequest("/loginIndex");
  });

  // Actions that requires authorization
  MyWebServer.on("/SendMEP",                   HTTP_GET, []() {
    if(CheckLogin())
    {
      
      SendMEPRequest(MyWebServer.arg("PredefinedMEPPackage"), MyWebServer.arg("RawMEPPackage"));
      RedirectWebRequest("/");
    }
    else
      RedirectWebRequest("/loginIndex");    
  });

  MyWebServer.on("/SavePreferencesAndRestart", HTTP_POST, []() {
    if(CheckLogin())
    {
      bool mqttEnable=false;
      mqttEnable = MyWebServer.arg("mqttenable") == "1"?true:false;
      Serial.printf("SavePreferencesAndRestart, mqttenable_str=%s, mqttenable_bool=%d\r\n",MyWebServer.arg("mqttenable"),mqttEnable);

      StoreNewConfig(MyWebServer.arg("ssid"),
                      MyWebServer.arg("pwd"),
                      MyWebServer.arg("userlogin"),
                      MyWebServer.arg("userpwd"),
                      MyWebServer.arg("mepkey"),
                      mqttEnable,
                      MyWebServer.arg("mqtttopic"),
                      MyWebServer.arg("mqttserver"),
                      MyWebServer.arg("mqttuser"),
                      MyWebServer.arg("mqttpassword")
                      );
      RedirectWebRequest("/");
      delay(5000);
      preferences.end();  
      ESP.restart();
    }
    else
      RedirectWebRequest("/loginIndex");    
  });
  
  MyWebServer.on("/updateFirmware",            HTTP_POST, []() {
    if(CheckLogin())
    {
      if(Update.hasError())
      {
        MyWebServer.sendHeader("Connection", "close");
        MyWebServer.send(200, "text/plain", "UPDATE FAILED!!");
      }
    }
    else
      RedirectWebRequest("/loginIndex");    
  },
  HandleFirmwareUpload); // Receive and save the file
}
