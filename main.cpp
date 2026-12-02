#include <SFML/OpenGL.hpp>
#include <SFML/Window.hpp>

#include <algorithm>
#include <chrono>
#include <cmath>
#include <condition_variable>
#include <cstdint>
#include <functional>
#include <iostream>
#include <memory>
#include <mutex>
#include <optional>
#include <queue>
#include <stdexcept>
#include <thread>
#include <typeindex>
#include <unordered_map>
#include <unordered_set>
#include <utility>
#include <vector>

// ============================================================================
// 1. Dependency Injection Container
// ============================================================================
class ServiceRegistry {
public:
    template <typename Interface, typename Implementation, typename... Args>
    void register_singleton(Args&&... args) {
        auto instance = std::make_shared<Implementation>(std::forward<Args>(args)...);
        services_[std::type_index(typeid(Interface))] = std::static_pointer_cast<void>(instance);
    }

    template <typename Interface>
    std::shared_ptr<Interface> resolve() const {
        auto it = services_.find(std::type_index(typeid(Interface)));
        if (it == services_.end()) {
            throw std::runtime_error("Service not registered.");
        }
        return std::static_pointer_cast<Interface>(it->second);
    }

private:
    std::unordered_map<std::type_index, std::shared_ptr<void>> services_;
};

// ============================================================================
// 2. Worker Thread Pool (Background Chunk Generation)
// ============================================================================
class ThreadPool {
public:
    explicit ThreadPool(std::size_t count = default_thread_count()) {
        for (std::size_t i = 0; i < count; ++i) {
            workers_.emplace_back([this] { worker_loop(); });
        }
    }

    template <typename F>
    void enqueue(F&& task) {
        {
            std::scoped_lock lock(mutex_);
            if (stop_) return;
            tasks_.emplace(std::forward<F>(task));
        }
        cv_.notify_one();
    }

    void shutdown() {
        {
            std::scoped_lock lock(mutex_);
            if (stop_) return;
            stop_ = true;
        }
        cv_.notify_all();
        for (auto& worker : workers_) {
            if (worker.joinable()) {
                worker.join();
            }
        }
        workers_.clear();
    }

    ~ThreadPool() { shutdown(); }

private:
    static std::size_t default_thread_count() {
        const auto hw = std::thread::hardware_concurrency();
        return hw > 1 ? static_cast<std::size_t>(hw - 1) : 1;
    }

    void worker_loop() {
        while (true) {
            std::function<void()> task;
            {
                std::unique_lock lock(mutex_);
                cv_.wait(lock, [this] { return stop_ || !tasks_.empty(); });
                if (stop_ && tasks_.empty()) {
                    return;
                }
                task = std::move(tasks_.front());
                tasks_.pop();
            }
            task();
        }
    }

    std::vector<std::thread> workers_;
    std::queue<std::function<void()>> tasks_;
    std::mutex mutex_;
    std::condition_variable cv_;
    bool stop_{false};
};

// ============================================================================
// 3. Thread-Safe Main-Thread Command Queue (Worker -> OpenGL Thread Bridge)
// ============================================================================
class MainThreadQueue {
public:
    void push(std::function<void()> fn) {
        std::scoped_lock lock(mutex_);
        queue_.push(std::move(fn));
    }

    void execute_all() {
        std::queue<std::function<void()>> local;
        {
            std::scoped_lock lock(mutex_);
            std::swap(local, queue_);
        }
        while (!local.empty()) {
            local.front()();
            local.pop();
        }
    }

private:
    std::mutex mutex_;
    std::queue<std::function<void()>> queue_;
};

// ============================================================================
// 4. Infinite Flat Chunk Data & Generator Service (No Textures)
// ============================================================================
struct ChunkCoord {
    int cx{0};
    int cz{0};

    bool operator==(const ChunkCoord& other) const noexcept {
        return cx == other.cx && cz == other.cz;
    }
};

struct ChunkCoordHash {
    std::size_t operator()(const ChunkCoord& c) const noexcept {
        const auto h1 = std::hash<int>{}(c.cx);
        const auto h2 = std::hash<int>{}(c.cz);
        return h1 ^ (h2 * 0x9e3779b9u + (h1 << 6) + (h1 >> 2));
    }
};

struct ChunkMesh {
    std::vector<float> vertices;      // x, y (always 0.0f), z
    std::vector<float> colors;        // solid per-tile r, g, b
    std::vector<std::uint32_t> indices;
};

class IFlatChunkGenerator {
public:
    virtual ~IFlatChunkGenerator() = default;
    virtual ChunkMesh build_chunk(ChunkCoord coord, int tiles_per_side, float tile_size) const = 0;
};

class FlatGridChunkGenerator : public IFlatChunkGenerator {
public:
    ChunkMesh build_chunk(ChunkCoord coord, int tiles_per_side, float tile_size) const override {
        const std::size_t tile_count = static_cast<std::size_t>(tiles_per_side * tiles_per_side);

        ChunkMesh mesh;
        mesh.vertices.reserve(tile_count * 4 * 3);
        mesh.colors.reserve(tile_count * 4 * 3);
        mesh.indices.reserve(tile_count * 6);

        const float chunk_span = static_cast<float>(tiles_per_side) * tile_size;
        const float origin_x = static_cast<float>(coord.cx) * chunk_span;
        const float origin_z = static_cast<float>(coord.cz) * chunk_span;

        std::uint32_t base_vertex = 0;

        for (int tz = 0; tz < tiles_per_side; ++tz) {
            for (int tx = 0; tx < tiles_per_side; ++tx) {
                const float x0 = origin_x + static_cast<float>(tx) * tile_size;
                const float z0 = origin_z + static_cast<float>(tz) * tile_size;
                const float x1 = x0 + tile_size;
                const float z1 = z0 + tile_size;

                // Pure vertex-colored flat shading (zero textures)
                const int global_tx = coord.cx * tiles_per_side + tx;
                const int global_tz = coord.cz * tiles_per_side + tz;
                const bool even = ((global_tx + global_tz) & 1) == 0;
                const bool chunk_edge = (tx == 0 || tz == 0);

                float r = even ? 0.24f : 0.28f;
                float g = even ? 0.27f : 0.31f;
                float b = even ? 0.31f : 0.35f;

                if (chunk_edge) {
                    r *= 0.86f;
                    g *= 0.86f;
                    b *= 0.86f;
                }

                // 4 corners on the flat y = 0.0f plane
                const float quad_verts[12] = {
                    x0, 0.0f, z0,
                    x1, 0.0f, z0,
                    x0, 0.0f, z1,
                    x1, 0.0f, z1
                };
                mesh.vertices.insert(mesh.vertices.end(), quad_verts, quad_verts + 12);

                for (int v = 0; v < 4; ++v) {
                    mesh.colors.push_back(r);
                    mesh.colors.push_back(g);
                    mesh.colors.push_back(b);
                }

                // Two counter-clockwise triangles facing +Y
                mesh.indices.push_back(base_vertex + 0);
                mesh.indices.push_back(base_vertex + 2);
                mesh.indices.push_back(base_vertex + 1);

                mesh.indices.push_back(base_vertex + 1);
                mesh.indices.push_back(base_vertex + 2);
                mesh.indices.push_back(base_vertex + 3);

                base_vertex += 4;
            }
        }

        return mesh;
    }
};

// ============================================================================
// 5. 3D Camera & OpenGL Infinite Flat Renderer
// ============================================================================
struct Camera3D {
    float x{0.0f};
    float y{14.0f};
    float z{24.0f};
    float yaw{0.0f};
    float pitch{-24.0f};
};

class IInfiniteMapRenderer {
public:
    virtual ~IInfiniteMapRenderer() = default;
    virtual void init() = 0;
    virtual void on_resize(unsigned int width, unsigned int height) = 0;
    virtual void toggle_wireframe() = 0;
    virtual void set_chunk(ChunkCoord coord, ChunkMesh&& mesh) = 0;
    virtual bool has_chunk(ChunkCoord coord) const = 0;
    virtual void prune_outside(ChunkCoord center, int keep_radius) = 0;
    virtual void render(const Camera3D& camera) = 0;
};

class OpenGLFlatMapRenderer : public IInfiniteMapRenderer {
public:
    void init() override {
        glEnable(GL_DEPTH_TEST);
        glDepthFunc(GL_LESS);
        glEnable(GL_CULL_FACE);
        glCullFace(GL_BACK);
        glDisable(GL_TEXTURE_2D);

        // Soft horizon fog so distant streaming chunks blend smoothly into the sky
        const float sky[4] = {0.76f, 0.84f, 0.92f, 1.0f};
        glClearColor(sky[0], sky[1], sky[2], sky[3]);
        glEnable(GL_FOG);
        glFogi(GL_FOG_MODE, GL_LINEAR);
        glFogfv(GL_FOG_COLOR, sky);
        glFogf(GL_FOG_START, 140.0f);
        glFogf(GL_FOG_END, 260.0f);
    }

    void on_resize(unsigned int width, unsigned int height) override {
        if (height == 0) height = 1;
        glViewport(0, 0, static_cast<GLsizei>(width), static_cast<GLsizei>(height));
        aspect_ = static_cast<float>(width) / static_cast<float>(height);
    }

    void toggle_wireframe() override {
        wireframe_ = !wireframe_;
    }

    void set_chunk(ChunkCoord coord, ChunkMesh&& mesh) override {
        chunks_[coord] = std::move(mesh);
    }

    bool has_chunk(ChunkCoord coord) const override {
        return chunks_.find(coord) != chunks_.end();
    }

    void prune_outside(ChunkCoord center, int keep_radius) override {
        for (auto it = chunks_.begin(); it != chunks_.end();) {
            const int dx = std::abs(it->first.cx - center.cx);
            const int dz = std::abs(it->first.cz - center.cz);
            if (dx > keep_radius || dz > keep_radius) {
                it = chunks_.erase(it);
            } else {
                ++it;
            }
        }
    }

    void render(const Camera3D& camera) override {
        glClear(GL_COLOR_BUFFER_BIT | GL_DEPTH_BUFFER_BIT);

        glMatrixMode(GL_PROJECTION);
        glLoadIdentity();
        apply_perspective(55.0, static_cast<double>(aspect_), 0.2, 300.0);

        glMatrixMode(GL_MODELVIEW);
        glLoadIdentity();
        glRotatef(-camera.pitch, 1.0f, 0.0f, 0.0f);
        glRotatef(camera.yaw,    0.0f, 1.0f, 0.0f);
        glTranslatef(-camera.x, -camera.y, -camera.z);

        glPolygonMode(GL_FRONT_AND_BACK, wireframe_ ? GL_LINE : GL_FILL);
        glEnableClientState(GL_VERTEX_ARRAY);
        glEnableClientState(GL_COLOR_ARRAY);

        for (const auto& [coord, mesh] : chunks_) {
            if (mesh.indices.empty()) continue;
            glVertexPointer(3, GL_FLOAT, 0, mesh.vertices.data());
            glColorPointer(3, GL_FLOAT, 0, mesh.colors.data());
            glDrawElements(GL_TRIANGLES,
                           static_cast<GLsizei>(mesh.indices.size()),
                           GL_UNSIGNED_INT,
                           mesh.indices.data());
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

    std::unordered_map<ChunkCoord, ChunkMesh, ChunkCoordHash> chunks_;
    float aspect_{16.0f / 9.0f};
    bool wireframe_{false};
};

// ============================================================================
// 6. Application Orchestrator (Infinite Chunk Streaming Loop)
// ============================================================================
class Application {
public:
    Application() {
        register_services();
        create_window();
        renderer_ = registry_.resolve<IInfiniteMapRenderer>();
        renderer_->init();
        renderer_->on_resize(1280, 720);
        stream_chunks_around_camera();
    }

    int run() {
        auto pool = registry_.resolve<ThreadPool>();
        auto main_queue = registry_.resolve<MainThreadQueue>();

        using clock = std::chrono::steady_clock;
        auto previous = clock::now();

        while (window_.isOpen() && running_) {
            const auto current = clock::now();
            const float dt = std::chrono::duration<float>(current - previous).count();
            previous = current;

            process_events();
            update_camera(dt);
            stream_chunks_around_camera();

            // Upload newly generated chunks on the OpenGL owner thread
            main_queue->execute_all();

            renderer_->render(camera_);
            window_.display();
        }

        pool->shutdown();
        window_.close();
        return 0;
    }

private:
    static constexpr int kTilesPerChunk = 16;
    static constexpr float kTileSize = 2.0f;
    static constexpr float kChunkSpan = kTilesPerChunk * kTileSize; // 32.0 world units
    static constexpr int kViewRadiusChunks = 8;

    void register_services() {
        registry_.register_singleton<ThreadPool, ThreadPool>();
        registry_.register_singleton<MainThreadQueue, MainThreadQueue>();
        registry_.register_singleton<IFlatChunkGenerator, FlatGridChunkGenerator>();
        registry_.register_singleton<IInfiniteMapRenderer, OpenGLFlatMapRenderer>();
    }

    void stream_chunks_around_camera() {
        const ChunkCoord center{
            static_cast<int>(std::floor(camera_.x / kChunkSpan)),
            static_cast<int>(std::floor(camera_.z / kChunkSpan))
        };

        auto pool = registry_.resolve<ThreadPool>();
        auto generator = registry_.resolve<IFlatChunkGenerator>();
        auto main_queue = registry_.resolve<MainThreadQueue>();
        auto renderer = renderer_;

        for (int dz = -kViewRadiusChunks; dz <= kViewRadiusChunks; ++dz) {
            for (int dx = -kViewRadiusChunks; dx <= kViewRadiusChunks; ++dx) {
                const ChunkCoord target{center.cx + dx, center.cz + dz};
                if (renderer->has_chunk(target) || in_flight_.count(target) > 0) {
                    continue;
                }

                in_flight_.insert(target);
                pool->enqueue([this, generator, main_queue, renderer, target] {
                    ChunkMesh mesh = generator->build_chunk(target, kTilesPerChunk, kTileSize);
                    main_queue->push([this, renderer, target, m = std::move(mesh)]() mutable {
                        in_flight_.erase(target);
                        renderer->set_chunk(target, std::move(m));
                    });
                });
            }
        }

        // Unload far chunks behind the camera to keep memory constant forever
        renderer->prune_outside(center, kViewRadiusChunks + 2);
    }

    void create_window() {
        sf::ContextSettings settings;
        settings.depthBits = 24;
        settings.stencilBits = 8;
#if SFML_VERSION_MAJOR >= 3
        settings.antiAliasingLevel = 4;
        window_.create(sf::VideoMode({1280, 720}),
                       "Infinite Flat 3D Map (No Textures) | WASD: Move | Drag Mouse: Look | G: Wireframe",
                       sf::Style::Default, sf::State::Windowed, settings);
#else
        settings.antialiasingLevel = 4;
        window_.create(sf::VideoMode(1280, 720),
                       "Infinite Flat 3D Map (No Textures) | WASD: Move | Drag Mouse: Look | G: Wireframe",
                       sf::Style::Default, settings);
#endif
        window_.setVerticalSyncEnabled(true);
        (void)window_.setActive(true);
    }

    void process_events() {
#if SFML_VERSION_MAJOR >= 3
        while (const std::optional event = window_.pollEvent()) {
            if (event->is<sf::Event::Closed>()) {
                running_ = false;
            } else if (const auto* resized = event->getIf<sf::Event::Resized>()) {
                renderer_->on_resize(resized->size.x, resized->size.y);
            } else if (const auto* key = event->getIf<sf::Event::KeyPressed>()) {
                if (key->code == sf::Keyboard::Key::G) renderer_->toggle_wireframe();
                if (key->code == sf::Keyboard::Key::Escape) running_ = false;
            } else if (const auto* wheel = event->getIf<sf::Event::MouseWheelScrolled>()) {
                camera_.y = std::clamp(camera_.y - wheel->delta * 2.5f, 1.0f, 140.0f);
            }
        }
#else
        sf::Event event{};
        while (window_.pollEvent(event)) {
            if (event.type == sf::Event::Closed) {
                running_ = false;
            } else if (event.type == sf::Event::Resized) {
                renderer_->on_resize(event.size.width, event.size.height);
            } else if (event.type == sf::Event::KeyPressed) {
                if (event.key.code == sf::Keyboard::G) renderer_->toggle_wireframe();
                if (event.key.code == sf::Keyboard::Escape) running_ = false;
            } else if (event.type == sf::Event::MouseWheelScrolled) {
                camera_.y = std::clamp(camera_.y - event.mouseWheelScroll.delta * 2.5f, 1.0f, 140.0f);
            }
        }
#endif
    }

    void update_camera(float dt) {
        if (!window_.hasFocus()) {
            dragging_ = false;
            return;
        }

        const sf::Vector2i mouse_pos = sf::Mouse::getPosition(window_);
#if SFML_VERSION_MAJOR >= 3
        const bool mouse_down = sf::Mouse::isButtonPressed(sf::Mouse::Button::Left)
                             || sf::Mouse::isButtonPressed(sf::Mouse::Button::Right);
#else
        const bool mouse_down = sf::Mouse::isButtonPressed(sf::Mouse::Left)
                             || sf::Mouse::isButtonPressed(sf::Mouse::Right);
#endif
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

#if SFML_VERSION_MAJOR >= 3
        using K = sf::Keyboard::Key;
#else
        using K = sf::Keyboard;
#endif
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

    ServiceRegistry registry_;
    sf::Window window_;
    std::shared_ptr<IInfiniteMapRenderer> renderer_;
    std::unordered_set<ChunkCoord, ChunkCoordHash> in_flight_;
    Camera3D camera_{};
    sf::Vector2i last_mouse_{0, 0};
    bool dragging_{false};
    bool running_{true};
};

int main() {
    try {
        Application app;
        return app.run();
    } catch (const std::exception& ex) {
        std::cerr << "Startup failure: " << ex.what() << "\n";
        return 1;
    }
}
