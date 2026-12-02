#include <SFML/OpenGL.hpp>
#include <SFML/Window.hpp>

#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstdint>
#include <functional>
#include <iostream>
#include <optional>
#include <stdexcept>
#include <unordered_set>
#include <vector>

namespace {

constexpr int kTilesPerChunk = 16;
constexpr float kTileSize = 2.0f;
constexpr float kChunkSpan = kTilesPerChunk * kTileSize;
constexpr int kViewRadiusChunks = 8;
constexpr int kKeepRadiusChunks = kViewRadiusChunks + 2;

struct ChunkCoord {
    int cx{0};
    int cz{0};

    bool operator==(const ChunkCoord& other) const noexcept { return cx == other.cx && cz == other.cz; }
};

struct ChunkCoordHash {
    std::size_t operator()(const ChunkCoord& c) const noexcept {
        const auto h1 = std::hash<int>{}(c.cx);
        const auto h2 = std::hash<int>{}(c.cz);
        return h1 ^ (h2 * 0x9e3779b9u + (h1 << 6) + (h1 >> 2));
    }
};

struct ChunkMesh {
    std::vector<float> vertices; // x, y (always 0.0f), z
    std::vector<float> colors;   // solid per-tile r, g, b
    std::vector<std::uint32_t> indices;
};

ChunkMesh make_chunk_mesh() {
    // An even tile count keeps the checkerboard in phase across chunk boundaries.
    static_assert(kTilesPerChunk % 2 == 0);
    constexpr int tile_count = kTilesPerChunk * kTilesPerChunk;

    ChunkMesh mesh;
    mesh.vertices.reserve(tile_count * 4 * 3);
    mesh.colors.reserve(tile_count * 4 * 3);
    mesh.indices.reserve(tile_count * 6);

    for (int tz = 0; tz < kTilesPerChunk; ++tz) {
        for (int tx = 0; tx < kTilesPerChunk; ++tx) {
            const float x0 = static_cast<float>(tx) * kTileSize;
            const float z0 = static_cast<float>(tz) * kTileSize;
            const float x1 = x0 + kTileSize;
            const float z1 = z0 + kTileSize;
            const bool even = (tx + tz) % 2 == 0;
            const float shade = (tx == 0 || tz == 0) ? 0.86f : 1.0f;
            const float r = (even ? 0.24f : 0.28f) * shade;
            const float g = (even ? 0.27f : 0.31f) * shade;
            const float b = (even ? 0.31f : 0.35f) * shade;

            const auto base = static_cast<std::uint32_t>(mesh.vertices.size() / 3);
            mesh.vertices.insert(mesh.vertices.end(),
                                 {x0, 0.0f, z0, x1, 0.0f, z0, x0, 0.0f, z1, x1, 0.0f, z1});
            for (int vertex = 0; vertex < 4; ++vertex) {
                mesh.colors.insert(mesh.colors.end(), {r, g, b});
            }
            // Two counter-clockwise triangles facing +Y.
            mesh.indices.insert(mesh.indices.end(), {base, base + 2, base + 1, base + 1, base + 2, base + 3});
        }
    }

    return mesh;
}

struct Camera3D {
    float x{0.0f};
    float y{14.0f};
    float z{24.0f};
    float yaw{0.0f};
    float pitch{-24.0f};
};

using ChunkCoords = std::unordered_set<ChunkCoord, ChunkCoordHash>;

class Terrain {
public:
    void update(const Camera3D& camera) {
        const ChunkCoord center{static_cast<int>(std::floor(camera.x / kChunkSpan)),
                                static_cast<int>(std::floor(camera.z / kChunkSpan))};
        if (center_ == center) return;
        center_ = center;

        for (auto it = chunks_.begin(); it != chunks_.end();) {
            if (std::abs(it->cx - center.cx) > kKeepRadiusChunks ||
                std::abs(it->cz - center.cz) > kKeepRadiusChunks) {
                it = chunks_.erase(it);
            } else {
                ++it;
            }
        }
        for (int dz = -kViewRadiusChunks; dz <= kViewRadiusChunks; ++dz) {
            for (int dx = -kViewRadiusChunks; dx <= kViewRadiusChunks; ++dx) {
                chunks_.insert({center.cx + dx, center.cz + dz});
            }
        }
    }

    const ChunkCoords& chunks() const { return chunks_; }

private:
    std::optional<ChunkCoord> center_;
    ChunkCoords chunks_;
};

class OpenGLFlatMapRenderer {
public:
    void init() {
        glEnable(GL_DEPTH_TEST);
        glDepthFunc(GL_LESS);
        glEnable(GL_CULL_FACE);
        glCullFace(GL_BACK);
        glDisable(GL_TEXTURE_2D);

        // Soft horizon fog so distant chunks blend smoothly into the sky
        const float sky[4] = {0.76f, 0.84f, 0.92f, 1.0f};
        glClearColor(sky[0], sky[1], sky[2], sky[3]);
        glEnable(GL_FOG);
        glFogi(GL_FOG_MODE, GL_LINEAR);
        glFogfv(GL_FOG_COLOR, sky);
        glFogf(GL_FOG_START, 140.0f);
        glFogf(GL_FOG_END, 260.0f);
    }

    void on_resize(sf::Vector2u size) {
        glViewport(0, 0, static_cast<GLsizei>(size.x), static_cast<GLsizei>(size.y));
        aspect_ = static_cast<float>(std::max(size.x, 1u)) / static_cast<float>(std::max(size.y, 1u));
    }

    void toggle_wireframe() { wireframe_ = !wireframe_; }

    void render(const Camera3D& camera, const ChunkCoords& chunks) {
        glClear(GL_COLOR_BUFFER_BIT | GL_DEPTH_BUFFER_BIT);

        glMatrixMode(GL_PROJECTION);
        glLoadIdentity();
        apply_perspective(55.0, static_cast<double>(aspect_), 0.2, 300.0);

        glMatrixMode(GL_MODELVIEW);
        glLoadIdentity();
        glRotatef(-camera.pitch, 1.0f, 0.0f, 0.0f);
        glRotatef(camera.yaw, 0.0f, 1.0f, 0.0f);
        glTranslatef(-camera.x, -camera.y, -camera.z);

        glPolygonMode(GL_FRONT_AND_BACK, wireframe_ ? GL_LINE : GL_FILL);
        glEnableClientState(GL_VERTEX_ARRAY);
        glEnableClientState(GL_COLOR_ARRAY);

        glVertexPointer(3, GL_FLOAT, 0, mesh_.vertices.data());
        glColorPointer(3, GL_FLOAT, 0, mesh_.colors.data());
        for (const auto& coord : chunks) {
            glPushMatrix();
            glTranslatef(coord.cx * kChunkSpan, 0.0f, coord.cz * kChunkSpan);
            glDrawElements(GL_TRIANGLES, static_cast<GLsizei>(mesh_.indices.size()), GL_UNSIGNED_INT,
                           mesh_.indices.data());
            glPopMatrix();
        }

        glDisableClientState(GL_COLOR_ARRAY);
        glDisableClientState(GL_VERTEX_ARRAY);
        glPolygonMode(GL_FRONT_AND_BACK, GL_FILL);
    }

private:
    static void apply_perspective(double fov_deg, double aspect, double z_near, double z_far) {
        constexpr double pi = 3.14159265358979323846;
        const double f_h = std::tan(fov_deg * pi / 360.0) * z_near;
        const double f_w = f_h * aspect;
        glFrustum(-f_w, f_w, -f_h, f_h, z_near, z_far);
    }

    const ChunkMesh mesh_ = make_chunk_mesh();
    float aspect_{16.0f / 9.0f};
    bool wireframe_{false};
};

class Application {
public:
    Application() {
        create_window();
        renderer_.init();
        renderer_.on_resize(window_.getSize());
    }

    int run() {
        using clock = std::chrono::steady_clock;
        auto previous = clock::now();

        while (window_.isOpen() && running_) {
            const auto current = clock::now();
            const float dt = std::chrono::duration<float>(current - previous).count();
            previous = current;

            process_events();
            if (!running_) break;
            update_camera(dt);
            terrain_.update(camera_);
            renderer_.render(camera_, terrain_.chunks());
            window_.display();
        }

        window_.close();
        return 0;
    }

private:
    void create_window() {
        sf::ContextSettings settings;
        settings.depthBits = 24;
        settings.stencilBits = 8;
        settings.antiAliasingLevel = 4;
        window_.create(sf::VideoMode({1280, 720}),
                       "Infinite Flat 3D Map (No Textures) | WASD: Move | Drag Mouse: Look | G: Wireframe",
                       sf::Style::Default, sf::State::Windowed, settings);
        if (!window_.setActive(true)) {
            throw std::runtime_error("Could not activate the OpenGL window.");
        }
        window_.setFramerateLimit(120);
        window_.setKeyRepeatEnabled(false);
    }

    void process_events() {
        while (const std::optional event = window_.pollEvent()) {
            if (event->is<sf::Event::Closed>()) {
                running_ = false;
            } else if (const auto* resized = event->getIf<sf::Event::Resized>()) {
                renderer_.on_resize(resized->size);
            } else if (const auto* key = event->getIf<sf::Event::KeyPressed>()) {
                if (key->code == sf::Keyboard::Key::G) renderer_.toggle_wireframe();
                if (key->code == sf::Keyboard::Key::Escape) running_ = false;
            } else if (const auto* wheel = event->getIf<sf::Event::MouseWheelScrolled>();
                       wheel && wheel->wheel == sf::Mouse::Wheel::Vertical) {
                camera_.y = std::clamp(camera_.y - wheel->delta * 2.5f, 1.0f, 140.0f);
            }
        }
    }

    void update_camera(float dt) {
        if (!window_.hasFocus()) {
            dragging_ = false;
            return;
        }

        const sf::Vector2i mouse_pos = sf::Mouse::getPosition(window_);
        const bool mouse_down = sf::Mouse::isButtonPressed(sf::Mouse::Button::Left) ||
                                sf::Mouse::isButtonPressed(sf::Mouse::Button::Right);
        if (mouse_down) {
            if (dragging_) {
                const float dx = static_cast<float>(mouse_pos.x - last_mouse_.x);
                const float dy = static_cast<float>(mouse_pos.y - last_mouse_.y);
                camera_.yaw += dx * 0.25f;
                camera_.pitch = std::clamp(camera_.pitch - dy * 0.25f, -89.0f, 89.0f);
            }
            dragging_ = true;
            last_mouse_ = mouse_pos;
        } else {
            dragging_ = false;
        }

        constexpr float deg_to_rad = 3.14159265358979323846f / 180.0f;
        const float yaw_rad = camera_.yaw * deg_to_rad;
        const float forward_x = std::sin(yaw_rad);
        const float forward_z = -std::cos(yaw_rad);
        const float right_x = std::cos(yaw_rad);
        const float right_z = std::sin(yaw_rad);

        using K = sf::Keyboard::Key;
        const bool boost = sf::Keyboard::isKeyPressed(K::F) || sf::Keyboard::isKeyPressed(K::LControl);
        const float speed = (boost ? 90.0f : 32.0f) * dt;

        if (sf::Keyboard::isKeyPressed(K::W) || sf::Keyboard::isKeyPressed(K::Up)) {
            camera_.x += forward_x * speed;
            camera_.z += forward_z * speed;
        }
        if (sf::Keyboard::isKeyPressed(K::S) || sf::Keyboard::isKeyPressed(K::Down)) {
            camera_.x -= forward_x * speed;
            camera_.z -= forward_z * speed;
        }
        if (sf::Keyboard::isKeyPressed(K::D) || sf::Keyboard::isKeyPressed(K::Right)) {
            camera_.x += right_x * speed;
            camera_.z += right_z * speed;
        }
        if (sf::Keyboard::isKeyPressed(K::A) || sf::Keyboard::isKeyPressed(K::Left)) {
            camera_.x -= right_x * speed;
            camera_.z -= right_z * speed;
        }
        if (sf::Keyboard::isKeyPressed(K::E) || sf::Keyboard::isKeyPressed(K::Space)) {
            camera_.y = std::min(140.0f, camera_.y + speed);
        }
        if (sf::Keyboard::isKeyPressed(K::Q) || sf::Keyboard::isKeyPressed(K::LShift)) {
            camera_.y = std::max(1.0f, camera_.y - speed);
        }
    }

    sf::Window window_;
    OpenGLFlatMapRenderer renderer_;
    Terrain terrain_;
    Camera3D camera_{};
    sf::Vector2i last_mouse_{0, 0};
    bool dragging_{false};
    bool running_{true};
};

} // namespace

int main() {
    try {
        Application app;
        return app.run();
    } catch (const std::exception& ex) {
        std::cerr << "Startup failure: " << ex.what() << "\n";
        return 1;
    }
}
