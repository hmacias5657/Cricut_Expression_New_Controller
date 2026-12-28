#include "wifi_server.h"
#include <Preferences.h>
#include <ESPmDNS.h>

static const char INDEX_HTML[] PROGMEM = R"rawliteral(
<!DOCTYPE html><html><head>
<meta charset="UTF-8"><meta name="viewport" content="width=device-width,initial-scale=1">
<title>CPlotter</title>
<style>
*{box-sizing:border-box;margin:0;padding:0}
body{font-family:sans-serif;background:#222;color:#eee;padding:16px}
h1{font-size:1.2rem;margin-bottom:12px}
textarea{width:100%;height:140px;background:#111;color:#0f0;border:1px solid #444;font:12px monospace;padding:8px;resize:vertical}
button{background:#0a6;color:#fff;border:none;padding:8px 16px;border-radius:4px;cursor:pointer;margin:4px 2px}
button:hover{background:#0c8}
input[type=file]{color:#eee;margin:8px 0}
label{display:block;margin:8px 0 4px;color:#aaa;font-size:0.85rem}
#log{background:#111;color:#0f0;border:1px solid #444;font:12px monospace;padding:8px;height:200px;overflow-y:auto;white-space:pre-wrap}
.row{display:flex;gap:8px;flex-wrap:wrap}
h2{font-size:1rem;margin:20px 0 4px}
form{max-width:360px}
form input:not([type=checkbox]){width:100%;background:#111;color:#eee;border:1px solid #444;padding:8px;font-size:1rem}
.msg{margin:8px 0;min-height:1.2em}
</style>
</head><body>
<h1>CPlotter</h1>
<div class=row>
<button onclick="sendCmd('G28')">Home</button>
<button onclick="sendCmd('M3')">Pen Down</button>
<button onclick="sendCmd('M5')">Pen Up</button>
<button onclick="sendCmd('?')">Report</button>
</div>
<label>Loaded file</label>
<div class=row>
<button onclick="sendCmd('$cut')">Start</button>
<button onclick="sendCmd('$pause')">Pause</button>
<button onclick="sendCmd('$resume')">Resume</button>
<button onclick="sendCmd('$stop')">Stop</button>
</div>
<label>Send GCode</label>
<textarea id=gcode>G21
G90
G0 X50 Y50
G1 X100 Y50 F1500
G1 X100 Y100
G1 X50 Y100
G1 X50 Y50
M5</textarea>
<div class=row>
<button onclick="runGcode()">Send</button>
<button onclick="document.getElementById('file').click()">Upload File</button>
</div>
<input type=file id=file accept=".gcode,.gco,.nc,.txt,.svg,.hpgl,.plt" hidden onchange="uploadFile(this)">
<label>Log</label>
<div id=log></div>

<h2>Connect to your Wi-Fi</h2>
<div class=msg id=joinState>Checking…</div>
<form id=join>
<label for=js>Network name</label><input id=js name=ssid maxlength=32 required autocapitalize=none autocorrect=off spellcheck=false>
<label for=jp>Password</label><input id=jp name=pass type=password maxlength=63 autocomplete=off>
<label><input type=checkbox onchange="show('jp',this)"> Show password</label>
<button>Connect</button> <button type=button id=forget hidden>Forget this network</button>
<div class=msg id=joinMsg role=status></div>
</form>

<h2>Plotter's own network</h2>
<form id=own>
<label for=os>Network name</label><input id=os name=ssid maxlength=32 required autocapitalize=none autocorrect=off spellcheck=false>
<label for=op>New password (8 to 63 characters)</label><input id=op name=pass type=password minlength=8 maxlength=63 required autocomplete=new-password>
<label><input type=checkbox onchange="show('op',this)"> Show password</label>
<button>Save</button>
<div class=msg id=ownMsg role=status></div>
</form>
<script>
const ws=new WebSocket('ws://'+location.host+'/ws');
ws.onmessage=function(e){const log=document.getElementById('log');log.textContent+=e.data+'\n';log.scrollTop=log.scrollHeight};
ws.onopen=function(){log('Connected')};
function log(m){const l=document.getElementById('log');l.textContent+=m+'\n';l.scrollTop=l.scrollHeight}
function sendCmd(c){ws.send(c)}
function runGcode(){sendCmd(document.getElementById('gcode').value)}
async function uploadFile(input){
 const f=input.files[0];if(!f)return;
 input.value='';log('Uploading '+f.name+'…');
 try{
  const r=await fetch('/upload?name='+encodeURIComponent(f.name),{method:'POST',headers:{'X-Plotter':'1','Content-Type':'application/octet-stream'},body:f});
  log(r.ok?f.name+' is loaded. Press Start to cut it.':'Upload failed: '+await r.text());
 }catch(e){log('Upload failed. No answer from the plotter.')}
}
const $=id=>document.getElementById(id);
function show(id,box){$(id).type=box.checked?'text':'password'}
let filled=false;
async function wifiState(){
 try{
  const w=await(await fetch('/wifi')).json();
  $('joinState').textContent={off:'Not connected to a network.',joining:'Connecting to '+w.ssid+'…',
   joined:'Connected to '+w.ssid+'. On that network, open http://cplotter.local or http://'+w.ip+'/CPlotter',
   failed:'Could not connect to '+w.ssid+'. Check the name and password.'}[w.state];
  $('forget').hidden=!w.ssid;
  if(!filled){$('js').value=w.ssid;$('os').value=w.own;filled=true}
 }catch(e){$('joinState').textContent='No answer from the plotter. Check that you are on its network.'}
}
async function saveWifi(fields,done){
 const msg=$(fields.action=='own'?'ownMsg':'joinMsg');
 try{
  const r=await fetch('/wifi',{method:'POST',headers:{'X-Plotter':'1'},body:new URLSearchParams(fields)});
  msg.textContent=r.ok?done:await r.text();
 }catch(e){msg.textContent='Could not reach the plotter. Try again.'}
}
$('join').onsubmit=e=>{e.preventDefault();saveWifi({action:'join',ssid:$('js').value,pass:$('jp').value},'Saved. The result appears above in a few seconds.')};
$('own').onsubmit=e=>{e.preventDefault();saveWifi({action:'own',ssid:$('os').value,pass:$('op').value},'Saved. The plotter network is restarting; reconnect with the new name and password.')};
$('forget').onclick=()=>{$('js').value=$('jp').value='';saveWifi({action:'forget'},'Network forgotten.')};
wifiState();setInterval(wifiState,3000);
</script></body></html>
)rawliteral";

// ─── Networks ─────────────────────────────────────────────────

void PlotterServer::begin(const char* apSsid, const char* apPass) {
    WiFi.persistent(false);         // stored in our own settings instead
    WiFi.setAutoReconnect(false);   // handleClient() decides when to retry
    if (!_started) {
        loadJoin();
        WiFi.setHostname(WEB_NAME);  // name shown by the router; must come before mode()
    }

    WiFi.mode(_join.ssid[0] ? WIFI_AP_STA : WIFI_AP);
    if (!WiFi.softAP(apSsid, apPass)) {
        // For example a password under 8 characters. Never lock the user out.
        Serial.println("error: invalid WiFi name or password, using the defaults");
        WiFi.softAP(WIFI_SSID, WIFI_PASS);
    }
    Serial.printf("AP started: %s (IP: %s)\n", WiFi.softAPSSID().c_str(), WiFi.softAPIP().toString().c_str());

    if (!_started) {
        _started = true;
        setupPages();
        _server.begin();
        if (MDNS.begin(WEB_NAME)) MDNS.addService("http", "tcp", HTTP_PORT);
        else Serial.println("error: could not start " WEB_NAME ".local");
        startJoin();
    }
}

void PlotterServer::loadJoin() {
    Preferences prefs;
    prefs.begin("plotter", true);
    strlcpy(_join.ssid, prefs.getString("sta_ssid", "").c_str(), sizeof(_join.ssid));
    strlcpy(_join.pass, prefs.getString("sta_pass", "").c_str(), sizeof(_join.pass));
    prefs.end();
}

void PlotterServer::saveJoin() {
    Preferences prefs;
    prefs.begin("plotter", false);
    prefs.putString("sta_ssid", _join.ssid);
    prefs.putString("sta_pass", _join.pass);
    prefs.end();
}

// Does not block; handleClient() follows the result.
void PlotterServer::startJoin() {
    if (!_join.ssid[0]) {
        _joinState = OFF;
        return;
    }
    Serial.printf("// joining WiFi %s\n", _join.ssid);
    WiFi.mode(WIFI_AP_STA);
    WiFi.begin(_join.ssid, _join.pass[0] ? _join.pass : nullptr);
    _joinAt = millis();
    _joinState = JOINING;
}

String PlotterServer::address() const {
    return (_joinState == JOINED ? WiFi.localIP() : WiFi.softAPIP()).toString();
}

bool PlotterServer::takeApChange(WifiCredentials& out) {
    // Give the browser time to receive the answer before the network restarts
    if (_pending != OWN_AP || millis() - _requestAt < 1000) return false;
    out = _request;
    _pending = NONE;
    return true;
}

bool PlotterServer::handleClient() {
    _ws.cleanupClients();

    const uint8_t action = _pending;
    if ((action == JOIN || action == FORGET) && millis() - _requestAt >= 1000) {
        _join = (action == JOIN) ? _request : WifiCredentials{};
        _pending = NONE;
        saveJoin();
        WiFi.disconnect();
        if (action == FORGET) WiFi.mode(WIFI_AP);
        startJoin();
        return true;
    }

    const bool up = WiFi.status() == WL_CONNECTED;
    switch (_joinState.load()) {
        case JOINING:
            if (up) {
                _joinState = JOINED;
                Serial.printf("// WiFi connected: http://%s/" WEB_NAME "\n", address().c_str());
                return true;
            }
            if (millis() - _joinAt > WIFI_JOIN_TIMEOUT_MS) {
                WiFi.disconnect();
                _joinAt = millis();
                _joinState = FAILED;
                Serial.println("// WiFi: could not connect");
            }
            break;
        case JOINED:
            if (!up) {
                Serial.println("// WiFi connection lost");
                startJoin();
                return true;
            }
            break;
        case FAILED:
            // Searching disturbs the plotter's own network, so not while it is in use
            if (millis() - _joinAt > WIFI_RETRY_MS && WiFi.softAPgetStationNum() == 0) startJoin();
            break;
        default:
            break;
    }
    return false;
}

// ─── Web page ─────────────────────────────────────────────────

static String jsonString(const String& in) {
    String out = "\"";
    for (char c : in) {
        if (c == '"' || c == '\\') { out += '\\'; out += c; }
        else if ((uint8_t)c < 0x20) out += ' ';
        else out += c;
    }
    return out + "\"";
}

// Passwords are never sent back to the browser.
void PlotterServer::onWifiStatus(AsyncWebServerRequest* r) {
    static const char* const NAMES[] = {"off", "joining", "joined", "failed"};
    const uint8_t state = _joinState;
    String json = String("{\"state\":\"") + NAMES[state] + "\",\"ssid\":" + jsonString(_join.ssid) +
                  ",\"ip\":\"" + WiFi.localIP().toString() + "\",\"own\":" + jsonString(WiFi.softAPSSID()) + "}";
    AsyncWebServerResponse* res = r->beginResponse(200, "application/json", json);
    res->addHeader("Cache-Control", "no-store");
    r->send(res);
}

void PlotterServer::onWifiSave(AsyncWebServerRequest* r) {
    // Other web sites cannot send this header, so they cannot change the settings
    if (!r->hasHeader("X-Plotter")) {
        r->send(403, "text/plain", "Use the plotter's web page.");
        return;
    }
    const String action = r->hasParam("action", true) ? r->getParam("action", true)->value() : String();
    const String ssid = r->hasParam("ssid", true) ? r->getParam("ssid", true)->value() : String();
    const String pass = r->hasParam("pass", true) ? r->getParam("pass", true)->value() : String();

    const Pending next = action == "join" ? JOIN : action == "own" ? OWN_AP : action == "forget" ? FORGET : NONE;
    if (next == NONE) {
        r->send(400, "text/plain", "Unknown action.");
        return;
    }
    if (next != FORGET) {
        if (ssid.length() < 1 || ssid.length() > 32) {
            r->send(400, "text/plain", "The network name must have 1 to 32 characters.");
            return;
        }
        const bool open = next == JOIN && pass.length() == 0;
        if (!open && (pass.length() < 8 || pass.length() > 63)) {
            r->send(400, "text/plain", "The password must have 8 to 63 characters.");
            return;
        }
    }

    uint8_t expected = NONE;
    if (!_pending.compare_exchange_strong(expected, WRITING)) {
        r->send(503, "text/plain", "Still applying the last change. Try again in a moment.");
        return;
    }
    strlcpy(_request.ssid, ssid.c_str(), sizeof(_request.ssid));
    strlcpy(_request.pass, pass.c_str(), sizeof(_request.pass));
    _requestAt = millis();
    _pending = next;
    r->send(200, "text/plain", "OK");
}

void PlotterServer::setupPages() {
    String lower = "/" WEB_NAME;
    lower.toLowerCase();
    for (const String& path : {String("/"), String("/" WEB_NAME), lower}) {
        _server.on(path.c_str(), HTTP_GET, [](AsyncWebServerRequest* r) {
            r->send_P(200, "text/html", INDEX_HTML);
        });
    }
    _server.on("/upload", HTTP_POST,
        [this](AsyncWebServerRequest* r) {
            if (_uploading != r) {
                r->send(409, "text/plain", "The plotter is busy, or the file is empty or larger than 4 MB.");
                return;
            }
            _uploading = nullptr;
            _upload.end(r->hasParam("name") ? r->getParam("name")->value().c_str() : "upload");
            r->send(200, "text/plain", "OK");
        },
        nullptr,
        [this](AsyncWebServerRequest* r, uint8_t* data, size_t len, size_t index, size_t total) {
            if (index == 0 && !_uploading && r->hasHeader("X-Plotter") && _upload.begin(total)) {
                _uploading = r;
                r->onDisconnect([this, r]() {
                    if (_uploading != r) return;
                    _uploading = nullptr;
                    _upload.end(nullptr);
                });
            }
            if (_uploading == r) _upload.data(data, len);
        });
    _server.on("/wifi", HTTP_GET, [this](AsyncWebServerRequest* r) { onWifiStatus(r); });
    _server.on("/wifi", HTTP_POST, [this](AsyncWebServerRequest* r) { onWifiSave(r); });
    _ws.onEvent([this](AsyncWebSocket* s, AsyncWebSocketClient* c, AwsEventType t,
                        void* arg, uint8_t* data, size_t len) {
        if (t == WS_EVT_CONNECT) {
            _hasClient = true;
            Serial.printf("WS client #%u\n", c->id());
        } else if (t == WS_EVT_DISCONNECT) {
            _hasClient = false;
        } else if (t == WS_EVT_DATA) {
            AwsFrameInfo* info = (AwsFrameInfo*)arg;
            if (info->final && info->index == 0 && info->len == len) {
                ((char*)data)[len] = '\0';
                if (_cmdCb) _cmdCb((const char*)data, len);
            }
        }
    });
    _server.addHandler(&_ws);
}

void PlotterServer::broadcast(const char* msg) {
    _ws.textAll(msg);
}
