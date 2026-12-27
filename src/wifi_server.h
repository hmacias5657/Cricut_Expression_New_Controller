#pragma once
#include <WiFi.h>
#include <AsyncTCP.h>
#include <ESPAsyncWebServer.h>
#include <atomic>
#include <functional>
#include "config.h"

struct WifiCredentials {
    char ssid[33]{};
    char pass[65]{};
};

class PlotterServer {
    using CmdCallback = std::function<void(const char* line, size_t len)>;

public:
    // Starts the plotter's own network and joins the saved one, if any.
    // Call again to restart with a new name or password.
    void begin(const char* apSsid, const char* apPass);
    void setCmdCallback(CmdCallback cb) { _cmdCb = cb; }

    // File upload, called from the web server task
    struct UploadHooks {
        std::function<bool(size_t size)> begin;  // false = busy or too large
        std::function<void(const uint8_t* data, size_t len)> data;
        std::function<void(const char* name)> end;  // nullptr = upload was cut off
    };
    void setUploadHooks(const UploadHooks& h) { _upload = h; }
    void broadcast(const char* msg);
    bool handleClient();              // true when address() may have changed
    bool takeApChange(WifiCredentials& out);  // own network changed on the web page
    String address() const;           // address to open in a browser
    bool hasClient() { return _hasClient; }

private:
    AsyncWebServer _server{HTTP_PORT};
    AsyncWebSocket _ws{"/ws"};
    CmdCallback _cmdCb;
    UploadHooks _upload;
    AsyncWebServerRequest* _uploading{nullptr};  // web server task only
    bool _hasClient{false};

    // Changes from the web page arrive on the web server task and are applied by
    // the main loop. The web task writes _request only while _pending is NONE.
    enum Pending : uint8_t { NONE, WRITING, JOIN, FORGET, OWN_AP };
    std::atomic<uint8_t> _pending{NONE};
    WifiCredentials _request;
    unsigned long _requestAt{0};

    // Joining an existing network (main loop)
    enum JoinState : uint8_t { OFF, JOINING, JOINED, FAILED };
    std::atomic<uint8_t> _joinState{OFF};
    WifiCredentials _join;
    unsigned long _joinAt{0};
    bool _started{false};

    void startJoin();
    void loadJoin();
    void saveJoin();
    void onWifiStatus(AsyncWebServerRequest* r);
    void onWifiSave(AsyncWebServerRequest* r);
    void setupPages();
    void onWsEvent(AsyncWebSocket* server, AsyncWebSocketClient* client,
                   AwsEventType type, void* arg, uint8_t* data, size_t len);
};
