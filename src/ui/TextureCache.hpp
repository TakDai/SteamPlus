#pragma once

#include "core/HttpClient.hpp"

#include <atomic>
#include <cstdint>
#include <deque>
#include <imgui.h>
#include <mutex>
#include <string>
#include <thread>
#include <unordered_map>
#include <unordered_set>
#include <vector>

namespace steamvault::ui {

// Asynchronous GPU Texture Cache for Steam Game Capsules & User Avatars
// Downloads JPEG/PNG images on a background worker thread, decodes via stb_image,
// and uploads up to N textures per frame on the main OpenGL thread (zero UI stutter!).
class TextureCache {
public:
    explicit TextureCache(const HttpClient& http);
    ~TextureCache();

    // Call once per frame on the main OpenGL thread to upload decoded images
    void pumpMainThreadUploads(int maxUploadsPerFrame = 4);

    // Get Steam small capsule texture for an AppID (returns 0 while loading in background)
    ImTextureID getAppCapsule(uint32_t appId);

    // Get arbitrary URL texture (e.g., user Steam avatar)
    ImTextureID getUrlTexture(const std::string& url);

    void shutdown();

private:
    struct DecodedImage {
        std::string key;
        int width = 0;
        int height = 0;
        std::vector<unsigned char> rgba;
    };

    void workerLoop();
    void enqueueDownload(const std::string& key, const std::string& url);

    const HttpClient& http_;

    std::atomic<bool> stop_{false};
    std::thread worker_;

    std::mutex mutex_;
    std::unordered_map<std::string, unsigned int> glTextures_; // key -> GLuint
    std::unordered_set<std::string> requested_;
    std::deque<std::pair<std::string, std::string>> downloadQueue_;
    std::deque<DecodedImage> uploadQueue_;
};

} // namespace steamvault::ui
