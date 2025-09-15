#include <windows.h>
#include <iostream>
#include <fstream>
#include <sstream>
#include <string>
#include <vector>
#include <ctime>
#include <curl/curl.h>
#include <nlohmann/json.hpp>

using json = nlohmann::json;

const std::string CONFIG_FILE = "config.json";
const std::string LOG_FILE = "log.txt";
const std::string HISTORY_FILE = "clipboard_history.txt";

// ======= Utility =======
void logError(const std::string& message) {
    std::ofstream log(LOG_FILE, std::ios::app);
    log << message << std::endl;
}

void showPopup(const std::string& title, const std::string& message) {
    MessageBoxA(NULL, message.c_str(), title.c_str(), MB_ICONERROR | MB_OK);
}

// ======= Clipboard Handling =======
std::string getClipboardText() {
    if (!OpenClipboard(nullptr)) return "";

    HANDLE hData = GetClipboardData(CF_TEXT);
    if (hData == nullptr) {
        CloseClipboard();
        return "";
    }

    char* pszText = static_cast<char*>(GlobalLock(hData));
    if (pszText == nullptr) {
        GlobalUnlock(hData);
        CloseClipboard();
        return "";
    }

    std::string text(pszText);

    GlobalUnlock(hData);
    CloseClipboard();

    return text;
}

void setClipboardText(const std::string& text) {
    if (!OpenClipboard(nullptr)) return;
    EmptyClipboard();

    HGLOBAL hGlob = GlobalAlloc(GMEM_MOVEABLE, text.size() + 1);
    if (!hGlob) {
        CloseClipboard();
        return;
    }

    memcpy(GlobalLock(hGlob), text.c_str(), text.size() + 1);
    GlobalUnlock(hGlob);
    SetClipboardData(CF_TEXT, hGlob);

    CloseClipboard();
}

// ======= Backup Clipboard =======
void backupClipboard(const std::string& text) {
    std::ofstream history(HISTORY_FILE, std::ios::app);
    if (!history.is_open()) return;

    std::time_t now = std::time(nullptr);
    char timeStr[26];               // ctime_s writes exactly 26 characters
    ctime_s(timeStr, sizeof(timeStr), &now);

    history << "=== " << timeStr << " ===\n";
    history << text << "\n\n";
}

// ======= Config Handling =======
std::string loadApiKey() {
    std::ifstream config(CONFIG_FILE);
    if (!config.is_open()) return "";

    json j;
    config >> j;
    return j.value("api_key", "");
}

void saveApiKey(const std::string& apiKey) {
    json j;
    j["api_key"] = apiKey;
    std::ofstream config(CONFIG_FILE);
    config << j.dump(4);
}

// ======= CURL Helper =======
size_t WriteCallback(void* contents, size_t size, size_t nmemb, std::string* s) {
    size_t totalSize = size * nmemb;
    s->append((char*)contents, totalSize);
    return totalSize;
}

// ======= Gemini Request =======
json callGemini(const std::string& apiKey, const std::string& inputText, const std::string& mode) {
    CURL* curl;
    CURLcode res;
    std::string readBuffer;

    std::string url = "https://generativelanguage.googleapis.com/v1beta/models/gemini-2.0-flash:generateContent?key=" + apiKey;

    curl_global_init(CURL_GLOBAL_ALL);
    curl = curl_easy_init();

    if (!curl) {
        logError("CURL init failed.");
        return {};
    }

    // Different prompts based on rewrite mode
    std::string prompt;
    if (mode == "summarize")
        prompt = "Summarize the following text:\n\n" + inputText;
    else if (mode == "expand")
        prompt = "Expand the following text with more detail:\n\n" + inputText;
    else if (mode == "simplify")
        prompt = "Simplify the following text:\n\n" + inputText;
    else
        prompt = "Rewrite the following text in three different styles: formal, casual, and concise:\n\n" + inputText;

    json requestBody = {
        {"contents", {
            {
                {"parts", {
                    {{"text", prompt}}
                }}
            }
        }}
    };

    std::string jsonData = requestBody.dump();

    struct curl_slist* headers = NULL;
    headers = curl_slist_append(headers, "Content-Type: application/json");

    curl_easy_setopt(curl, CURLOPT_URL, url.c_str());
    curl_easy_setopt(curl, CURLOPT_HTTPHEADER, headers);
    curl_easy_setopt(curl, CURLOPT_POSTFIELDS, jsonData.c_str());
    curl_easy_setopt(curl, CURLOPT_WRITEFUNCTION, WriteCallback);
    curl_easy_setopt(curl, CURLOPT_WRITEDATA, &readBuffer);

    res = curl_easy_perform(curl);

    if (res != CURLE_OK) {
        logError("CURL error: " + std::string(curl_easy_strerror(res)));
    }

    curl_easy_cleanup(curl);
    curl_global_cleanup();

    try {
        return json::parse(readBuffer);
    }
    catch (std::exception& e) {
        logError("JSON parse error: " + std::string(e.what()));
        return {};
    }
}

// ======= Test API Key =======
bool testApiKey(const std::string& apiKey) {
    json testResponse = callGemini(apiKey, "Hello, this is a test.", "summarize");
    return !(testResponse.contains("error"));
}

// ======= Main =======
int main() {
    std::string apiKey = loadApiKey();

    // Validate or ask for API key
    while (apiKey.empty() || !testApiKey(apiKey)) {
        if (!apiKey.empty()) {
            showPopup("Invalid API Key", "The provided Gemini API key is invalid. Please try again.");
        }

        std::cout << "Enter your Gemini API key: ";
        std::getline(std::cin, apiKey);

        if (!testApiKey(apiKey)) {
            apiKey.clear();
        }
        else {
            saveApiKey(apiKey);
        }
    }

    // Select rewrite mode
    std::cout << "Select rewrite mode:\n";
    std::cout << "1) Summarize\n2) Expand\n3) Simplify\n4) Rewrite (default)\nChoice: ";
    int modeChoice;
    std::cin >> modeChoice;

    std::string mode;
    switch (modeChoice) {
    case 1: mode = "summarize"; break;
    case 2: mode = "expand"; break;
    case 3: mode = "simplify"; break;
    default: mode = "rewrite"; break;
    }

    // Get clipboard text
    std::string clipboardText = getClipboardText();
    if (clipboardText.empty()) {
        showPopup("Clipboard Error", "No text found in the clipboard.");
        return 1;
    }

    // Backup clipboard before rewriting
    backupClipboard(clipboardText);

    // Call Gemini
    json response = callGemini(apiKey, clipboardText, mode);

    if (response.contains("error")) {
        std::string errorMessage = response["error"]["message"].get<std::string>();
        showPopup("Gemini API Error", errorMessage);
        logError("Gemini API Error: " + errorMessage);
        return 1;
    }

    if (!response.contains("candidates")) {
        showPopup("Gemini Error", "No candidates received from Gemini.");
        return 1;
    }

    // Extract options
    std::vector<std::string> options;
    for (const auto& part : response["candidates"][0]["content"]["parts"]) {
        if (part.contains("text")) {
            options.push_back(part["text"].get<std::string>());
        }
    }

    // Display options
    std::cout << "\nChoose a rewrite option:\n";
    for (size_t i = 0; i < options.size(); i++) {
        std::cout << i + 1 << ") " << options[i] << "\n\n";
    }

    std::cout << "Enter number: ";
    int choice;
    std::cin >> choice;

    if (choice < 1 || choice >(int)options.size()) {
        showPopup("Invalid Choice", "You selected an invalid option.");
        return 1;
    }

    // Replace clipboard text
    setClipboardText(options[choice - 1]);
    std::cout << "Clipboard updated with selected rewrite.\n";

    return 0;
}
