#include "ui/TextureCache.hpp"

#include <GLFW/glfw3.h>
#include <chrono>

#define STB_IMAGE_IMPLEMENTATION
#define STBI_ONLY_JPEG
#define STBI_ONLY_PNG
#include <stb_image.h>

#ifndef GL_CLAMP_TO_EDGE
#define GL_CLAMP_TO_EDGE 0x812F
#endif

namespace steamvault::ui {

TextureCache::TextureCache(const HttpClient& http) : http_(http) {
    worker_ = std::thread([this]() { workerLoop(); });
}

TextureCache::~TextureCache() {
    shutdown();
}

void TextureCache::shutdown() {
    stop_ = true;
    if (worker_.joinable()) {
        worker_.join();
    }
    std::lock_guard<std::mutex> lock(mutex_);
    for (auto& [k, texId] : glTextures_) {
        if (texId != 0) {
            glDeleteTextures(1, &texId);
        }
    }
    glTextures_.clear();
}

ImTextureID TextureCache::getAppCapsule(uint32_t appId) {
    if (appId == 0) return 0;
    std::string key = "app_" + std::to_string(appId);
    std::string url = "https://shared.akamai.steamstatic.com/store_item_assets/steam/apps/" +
                      std::to_string(appId) + "/capsule_sm_120.jpg";

    std::lock_guard<std::mutex> lock(mutex_);
    auto it = glTextures_.find(key);
    if (it != glTextures_.end()) {
        return static_cast<ImTextureID>(static_cast<uintptr_t>(it->second));
    }
    enqueueDownload(key, url);
    return 0;
}

ImTextureID TextureCache::getUrlTexture(const std::string& url) {
    if (url.empty()) return 0;
    std::lock_guard<std::mutex> lock(mutex_);
    auto it = glTextures_.find(url);
    if (it != glTextures_.end()) {
        return static_cast<ImTextureID>(static_cast<uintptr_t>(it->second));
    }
    enqueueDownload(url, url);
    return 0;
}

void TextureCache::enqueueDownload(const std::string& key, const std::string& url) {
    if (requested_.count(key)) return;
    if (downloadQueue_.size() >= 180) return; // Bound queue to visible scrolled items
    requested_.insert(key);
    downloadQueue_.emplace_back(key, url);
}

void TextureCache::workerLoop() {
    while (!stop_) {
        std::pair<std::string, std::string> job;
        bool hasJob = false;
        {
            std::lock_guard<std::mutex> lock(mutex_);
            if (!downloadQueue_.empty()) {
                job = std::move(downloadQueue_.front());
                downloadQueue_.pop_front();
                hasJob = true;
            }
        }

        if (!hasJob) {
            std::this_thread::sleep_for(std::chrono::milliseconds(40));
            continue;
        }

        auto resp = http_.get(job.second, {}, "", 10);
        if (!resp.ok() || resp.body.empty()) continue;

        int w = 0, h = 0, comp = 0;
        unsigned char* pixels = stbi_load_from_memory(
            reinterpret_cast<const unsigned char*>(resp.body.data()),
            static_cast<int>(resp.body.size()),
            &w, &h, &comp, 4);

        if (pixels && w > 0 && h > 0) {
            DecodedImage img;
            img.key = job.first;
            img.width = w;
            img.height = h;
            img.rgba.assign(pixels, pixels + static_cast<size_t>(w * h * 4));
            stbi_image_free(pixels);

            std::lock_guard<std::mutex> lock(mutex_);
            uploadQueue_.push_back(std::move(img));
        } else if (pixels) {
            stbi_image_free(pixels);
        }
    }
}

void TextureCache::pumpMainThreadUploads(int maxUploadsPerFrame) {
    for (int i = 0; i < maxUploadsPerFrame; ++i) {
        DecodedImage img;
        {
            std::lock_guard<std::mutex> lock(mutex_);
            if (uploadQueue_.empty()) break;
            img = std::move(uploadQueue_.front());
            uploadQueue_.pop_front();
        }

        GLuint tex = 0;
        glGenTextures(1, &tex);
        glBindTexture(GL_TEXTURE_2D, tex);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
        glPixelStorei(GL_UNPACK_ALIGNMENT, 1);
        glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA, img.width, img.height, 0,
                     GL_RGBA, GL_UNSIGNED_BYTE, img.rgba.data());

        std::lock_guard<std::mutex> lock(mutex_);
        glTextures_[img.key] = tex;
    }
}

} // namespace steamvault::ui
