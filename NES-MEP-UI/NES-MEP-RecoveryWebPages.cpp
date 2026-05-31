#include <Arduino.h>
#include "SPIFFS.h"
#include <WebServer.h>
#include <Update.h>
#include "NES-MEP.h"
#include "NES-MEP-RecoveryWebPages.h"

extern WebServer MyWebServer;
extern long SecretLoginSession;
extern boolean APMode;
extern char user_password[];

File RecoveryFile; // Need to be global so it can be used between calls to HandleFirmwareUpload()
boolean RecoveryUploadRejected = false;

boolean RecoveryUploadAllowed()
{
  return APMode || (String(user_password) == "") || (MyWebServer.arg("LoginSession") == String(SecretLoginSession));
}

void FormatSPIFFS()
{
  if (!RecoveryUploadAllowed())
  {
    MyWebServer.send(401, "text/plain", "Unauthorized");
    return;
  }
  if (MyWebServer.arg("confirm") != "format")
  {
    MyWebServer.send(400, "text/plain", "Missing confirm=format");
    return;
  }
  Serial.printf("Format SPIFF: %i\r\n",  SPIFFS.format());
  MyWebServer.sendHeader("Location", "/recovery"); // Redirect the client to the success page
  MyWebServer.send(303);
}

void RemoveAllWWWFiles()
{
  File root = SPIFFS.open("/");
  File DeleteFile = root.openNextFile();
  while (DeleteFile)
  {
    if (strncmp(DeleteFile.name(), "/www_", 5) == 0)
    {
      Serial.printf("  Removing: %s\r\n", DeleteFile.name());
      SPIFFS.remove(DeleteFile.name());
    }
    DeleteFile = root.openNextFile();
  }
}

void SplitAllWWWFiles()
{
  String buffer;
  File outfile;
  File infile = SPIFFS.open("/update.wwws", FILE_READ);
  if (infile)
  {
    while (infile.available())
    {
      buffer = infile.readStringUntil('\n');
      if (buffer.endsWith("\r"))
      {
        buffer.remove(buffer.length()-1);
      }
      if (buffer.startsWith("/www_")) // New file
      {
        if (outfile)
        {
          outfile.close();
          Serial.printf("---EOF---\r\n");
        }
        outfile = SPIFFS.open(buffer, FILE_WRITE);
        Serial.printf("   Extracting file: %s\r\n", buffer.c_str());
        Serial.printf("---SOF---\r\n");
      }
      else
      {
        outfile.printf("%s\r\n", buffer.c_str());
        Serial.printf("%s\r\n", buffer.c_str());
      }
    }
    if (outfile)
    {
      outfile.close();
      Serial.printf("---EOF---\r\n");
    }
    infile.close();
  }
  Serial.printf("   Done extracting files!\r\n");
}

void HandleStaticRecovery()
{
  const char StaticRecoveryIndex[] PROGMEM = R"rawliteral(
<!doctype html>
<html lang='en'>
<head>
  <meta charset='utf-8'>
  <meta name='viewport' content='width=device-width, initial-scale=1'>
  <title>ESP32 MEP Recovery</title>
  <style>
    :root{color-scheme:dark;--bg:#07111f;--panel:rgba(15,23,42,.92);--line:rgba(148,163,184,.24);--text:#e5eefc;--muted:#94a3b8;--accent:#38bdf8;--ok:#34d399;--warn:#f59e0b}*{box-sizing:border-box}body{margin:0;min-height:100vh;background:radial-gradient(circle at top left,rgba(56,189,248,.2),transparent 32rem),linear-gradient(135deg,#07111f,#0f172a 50%,#111827);color:var(--text);font-family:system-ui,-apple-system,BlinkMacSystemFont,'Segoe UI',sans-serif}.wrap{width:min(760px,calc(100% - 28px));margin:0 auto;padding:28px 0 46px}.card{background:var(--panel);border:1px solid var(--line);border-radius:22px;box-shadow:0 20px 60px rgba(0,0,0,.35);padding:22px}.eyebrow{color:#22d3ee;text-transform:uppercase;letter-spacing:.14em;font-size:12px;font-weight:800;margin:0 0 7px}h1{font-size:clamp(30px,5vw,48px);line-height:1.1;margin:0 0 10px}.muted{color:var(--muted)}.notice{border-left:4px solid var(--warn);padding:12px 14px;border-radius:14px;background:rgba(245,158,11,.1);color:#fde68a}.button,input[type=submit],#file-label{border:1px solid rgba(56,189,248,.34);border-radius:999px;background:rgba(14,165,233,.12);color:#e0f2fe;cursor:pointer;display:inline-flex;align-items:center;justify-content:center;min-height:44px;padding:0 16px;font-weight:700}#file-label{width:100%;justify-content:flex-start;border-radius:14px;margin:12px 0}#prgbar{height:12px;border-radius:999px;overflow:hidden;background:rgba(148,163,184,.22);margin-top:12px}#bar{height:12px;width:0;background:linear-gradient(90deg,var(--accent),var(--ok))}a{color:#7dd3fc;text-decoration:none}
  </style>
</head>
<body>
  <main class='wrap'>
    <p class='eyebrow'>Recovery</p>
    <h1>ESP32 MEP recovery and update</h1>
    <p class='muted'>Upload firmware <code>.bin</code> first, wait for reboot and verify live meter data, then upload web bundle <code>.wwws</code>.</p>
    <section class='card'>
      <p class='notice'>Optional: format SPIFFS only when intentionally rebuilding the web filesystem.</p><form method='post' action='/formatSPIFFS' id='format_form' onsubmit="return confirm('Format SPIFFS?')"><input type='hidden' name='confirm' value='format'><input class='button' type='submit' value='Format SPIFFS'></form>
      <form method='post' enctype='multipart/form-data' action='/recovery' id='upload_form'>
        <input type='file' name='recoveryFile' id='file' style='display:none' accept='.wwws,.bin'>
        <label id='file-label' for='file'>Choose .bin or .wwws file...</label>
        <input class='button' type='submit' value='Upload'>
      </form>
      <div id='prg' class='muted'></div>
      <div id='prgbar'><div id='bar'></div></div>
      <p class='muted'>After firmware upload: wait a few seconds, then reload <a href='/recovery'>Recovery</a>. After web bundle upload: open <a href='/'>Home</a>.</p>
    </section>
  </main>
  <script>
    (function(){var f=document.getElementById('file'),l=document.getElementById('file-label'),form=document.getElementById('upload_form'),fmt=document.getElementById('format_form'),p=document.getElementById('prg'),b=document.getElementById('bar');if(location.search){form.action='/recovery'+location.search;fmt.action='/formatSPIFFS'+location.search;}f.addEventListener('change',function(){l.textContent=f.files&&f.files[0]?f.files[0].name:'Choose .bin or .wwws file...'});form.addEventListener('submit',function(e){e.preventDefault();if(!f.files||!f.files[0]){p.textContent='Select a file first.';return;}var x=new XMLHttpRequest();x.open('POST',location.pathname+location.search);x.upload.addEventListener('progress',function(evt){if(evt.lengthComputable){var pct=Math.round(evt.loaded/evt.total*100);p.textContent='progress: '+pct+'%';b.style.width=pct+'%';}});x.onload=function(){p.textContent=x.status>=200&&x.status<400?'Upload accepted. Follow the reload instructions above.':'Upload failed: HTTP '+x.status;};x.onerror=function(){p.textContent='Upload failed: network error';};x.send(new FormData(form));});})();
  </script>
</body>
</html>
  )rawliteral";

  Serial.printf("Recovery page opened. Awaiting file upload...\r\n");
  MyWebServer.sendHeader("Connection", "close");
  MyWebServer.send(200, "text/html", StaticRecoveryIndex);
}

void HandleFirmwareUpload()
{
  HTTPUpload& upload = MyWebServer.upload();
  if (!RecoveryUploadAllowed())
  {
    if (upload.status == UPLOAD_FILE_START)
      Serial.printf("Rejected unauthorized upload on %s\r\n", MyWebServer.uri().c_str());
    return;
  }
  String filename = upload.filename;
  if (upload.status == UPLOAD_FILE_START)
  {
    RecoveryUploadRejected = false;
    if (filename.endsWith(String(".bin")))
    {
      filename = "/update.bin";
      Serial.printf("HandleFirmwareUpload start...\r\nFilename: %s\r\n", filename.c_str());
      if (!Update.begin(UPDATE_SIZE_UNKNOWN)) //start with max available size
        Update.printError(Serial);
    }
    else if (filename.endsWith(String(".wwws")))
    {
      filename = "/update.wwws";
      Serial.printf("HandleFirmwareUpload start...\r\nFilename: %s\r\n", filename.c_str());
      RecoveryFile = SPIFFS.open(filename, FILE_WRITE); // Open the file for writing in SPIFFS (create if it doesn't exist)
    }
    else
    {
      RecoveryUploadRejected = true;
      Serial.printf("HandleFirmwareUpload/Could not identify file from filename: %s!!!\r\n", filename.c_str());
      return;
    }
  }
  else if (upload.status == UPLOAD_FILE_WRITE)
  {
    if (RecoveryUploadRejected)
      return;
    if (filename.endsWith(String(".bin")))
    {
      // flashing firmware to ESP
      if (Update.write(upload.buf, upload.currentSize) != upload.currentSize)
        Update.printError(Serial);
    }
    else if (filename.endsWith(String(".wwws")))
    {
      // Write the received bytes to the file
      if (RecoveryFile)
        if (RecoveryFile.write(upload.buf, upload.currentSize) != upload.currentSize)
          Serial.printf("Error while writing to: %s\r\n", filename.c_str());
    }
  }
  else if (upload.status == UPLOAD_FILE_END)
  {
    if (RecoveryUploadRejected)
    {
      MyWebServer.send(400, "text/plain", "Unsupported upload file type");
      return;
    }
    if (filename.endsWith(String(".bin")))
    {
      if (Update.end(true)) //true to set the size to the current progress
      {
        Serial.printf("Update Success: %u\r\nRebooting...\r\n", upload.totalSize);
        MyWebServer.sendHeader("Location", "/recovery"); // Redirect the client to the success page
        MyWebServer.send(303);
        delay(300);
        ESP.restart();
      }
      else
        Update.printError(Serial);
    }
    else if (filename.endsWith(String(".wwws")))
    {
      if (RecoveryFile)
      {
        RecoveryFile.close(); // Close the file
        Serial.printf("HandleFirmwareUpload/File Size: %i\r\n", upload.totalSize);
        Serial.printf("File with wwws (.wwws-file) was received:\r\n1. Removing all www files from SPIFFS...\r\n");
        RemoveAllWWWFiles();
        Serial.printf("2. Extracting www files from the received file...\r\n");
        SplitAllWWWFiles();
        Serial.printf("3. Deleting update.wwws file...\r\n");
        SPIFFS.remove("/update.wwws");
        Serial.printf("4. Done...\r\n");
        MyWebServer.sendHeader("Location", "/"); // Redirect the client to the success page
        MyWebServer.send(303);
      }
    }
  }
  else
  {
    Serial.printf("HandleFirmwareUpload/Upload failed!!!\r\n");
    MyWebServer.send(500, "text/plain", "500: Upload failed!!!");
  }
}

// Recovery pages (works without SPIFFS pages - can be used to flash and initialize SPIFFS)
void SetupRecoveryWebPages()
{
  MyWebServer.on("/recovery",     HTTP_GET,  []() {
    HandleStaticRecovery();
  });
  
  MyWebServer.on("/recovery",     HTTP_POST, []() {
    if (!RecoveryUploadAllowed())
    {
      MyWebServer.send(401, "text/plain", "Unauthorized");
      return;
    }
    if (RecoveryUploadRejected)
    {
      MyWebServer.send(400, "text/plain", "Unsupported upload file type");
      return;
    }
    MyWebServer.send(200);     // Send status 200 (OK) to tell the client we are ready to receive
  },
  HandleFirmwareUpload); // Receive and save the file
  
  MyWebServer.on("/formatSPIFFS", HTTP_POST, []() {
    FormatSPIFFS();
  });
}
