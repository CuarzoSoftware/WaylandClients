#include <SRMCore.h>
#include <SRMDevice.h>
#include <SRMConnector.h>
#include <SRMConnectorMode.h>
#include <RSurface.h>
#include <RPass.h>
#include <CZSpFd.h>

#include <cstring>
#include <wayland-client.h>
#include <drm-lease-v1.h>

using namespace CZ;

/**
 * @brief DRM lease protocol example
 *
 * This Wayland client:
 *   1. Binds to a random lease device global.
 *   2. Requests a lease for all available connectors.
 *   3. Initializes an SRMCore with the leased FDs.
 *   4. Displays a bouncing blue ball on each leased connector.
 *   5. Ends when the compositor revokes the lease.
 */

std::shared_ptr<SRMCore> srm;
wp_drm_lease_device_v1 *leaseDevice {};  // One of the DRM lease devices exposed by the compositor.
static std::unordered_set<CZSpFd> fds;   // File descriptors returned by lease requests.
static std::unordered_set<wp_drm_lease_connector_v1*> conns; // Connectors available for leasing.

// Ball position and velocity
static SkScalar x = 200.f, y = 200.f;
static SkScalar xDir = 1.f, yDir = 1.f;
static constexpr SkScalar kBallRadius = 50.f;
static constexpr SkScalar kBallSpeed  = 20.f;

// Wayland protocol listeners

static const wp_drm_lease_device_v1_listener devLis
{
    .drm_fd = [](void*, wp_drm_lease_device_v1*, Int32 fd)
    {
        // The compositor gives us a "monitoring fd", but we don't use it here
        close(fd);
    },
    .connector = [](void*, wp_drm_lease_device_v1*, wp_drm_lease_connector_v1 *conn)
    {
        // Track connectors as they are advertised
        conns.emplace(conn);
    },
    .done = [](void*, wp_drm_lease_device_v1*)
    {
        // End of connector enumeration roundtrip.
    },
    .released = [](void*, wp_drm_lease_device_v1*)
    {
        // Device released — tear down SRM.
        srm.reset();
    }
};

static const wp_drm_lease_v1_listener leaseLis
{
    .lease_fd = [](void*, wp_drm_lease_v1*, Int32 fd)
    {
        // The compositor grants us a DRM fd for the lease
        fds.emplace(fd);
    },
    .finished = [](void*, wp_drm_lease_v1*)
    {
        // Lease finished — SRM teardown
        srm.reset();
    }
};

// Binds to the first drm lease device global
static const wl_registry_listener regLis
{
    .global = [](void*, wl_registry *reg, UInt32 name, const char *interface, UInt32)
    {
        if (!leaseDevice && strcmp(interface, wp_drm_lease_device_v1_interface.name) == 0)
        {
            leaseDevice = static_cast<wp_drm_lease_device_v1*>(
                wl_registry_bind(reg, name, &wp_drm_lease_device_v1_interface, 1));
            wp_drm_lease_device_v1_add_listener(leaseDevice, &devLis, nullptr);
        }
    },
    .global_remove = [](auto, auto, auto) {}
};

// SRM connector rendering interface

static const SRMConnectorInterface connIface {
    .initializeGL = [](SRMConnector *connector, auto)
    {
        // Disable HW cursor, trigger initial repaint
        connector->setCursor(nullptr);
        connector->repaint();
    },
    .paintGL = [](SRMConnector *connector, auto) {
        const auto size = connector->currentMode()->size();

        auto surface = RSurface::WrapImage(connector->currentImage());
        auto pass    = surface->beginPass();
        auto *canvas = pass->getCanvas();

        // Clear screen
        canvas->clear(SK_ColorWHITE);

        // Draw the bouncing ball
        SkPaint paint;
        paint.setAntiAlias(true);
        paint.setColor(SK_ColorBLUE);
        canvas->drawCircle({x, y}, kBallRadius, paint);

        // Update position
        x += kBallSpeed * xDir;
        y += kBallSpeed * yDir;

        // Bounce off edges
        if (x + kBallRadius >= size.width())  xDir = -1.f;
        if (x - kBallRadius <= 0)             xDir =  1.f;
        if (y + kBallRadius >= size.height()) yDir = -1.f;
        if (y - kBallRadius <= 0)             yDir =  1.f;

        connector->repaint();
    },
    .presented     = [](auto, auto, auto) {},
    .discarded     = [](auto, auto, auto) {},
    .resizeGL      = [](auto, auto) {},
    .uninitializeGL= [](auto, auto) {}
};

int main() {

    setenv("CZ_SRM_LOG_LEVEL", "1", 1);
    setenv("CZ_REAM_LOG_LEVEL", "1", 1);

    // Connect to Wayland display
    wl_display *dpy = wl_display_connect(nullptr);
    assert(dpy);

    // Discover a DRM lease device
    wl_registry *reg = wl_display_get_registry(dpy);
    wl_registry_add_listener(reg, &regLis, nullptr);
    wl_display_roundtrip(dpy);
    assert("No wp_drm_lease_device_v1" && leaseDevice);

    // Collect available connectors
    wl_display_roundtrip(dpy);
    assert("0 connectors available" && !conns.empty());

    // Request a lease for all available connectors
    wp_drm_lease_request_v1 *req = wp_drm_lease_device_v1_create_lease_request(leaseDevice);
    for (auto *conn : conns)
        wp_drm_lease_request_v1_request_connector(req, conn);

    wp_drm_lease_v1 *lease = wp_drm_lease_request_v1_submit(req);
    wp_drm_lease_v1_add_listener(lease, &leaseLis, nullptr);

    wl_display_roundtrip(dpy);
    assert("Failed to get lease fd" && !fds.empty());

    // Initialize SRM with leased fds
    srm = SRMCore::Make(std::move(fds));
    assert("Failed to initialize SRM" && srm);

    // Initialize connectors and rendering
    size_t count = 0;
    for (auto *dev : srm->devices()) {
        for (auto *conn : dev->connectors()) {
            if (conn->isConnected()) {
                if (conn->initialize(&connIface, nullptr))
                    ++count;
            }
        }
    }

    printf("Initialized connectors: %zu\n", count);

    // Wait for the compositor to revoke the lease
    while (srm && wl_display_dispatch(dpy) >= 0) {}

    srm.reset();
    printf("Finished\n");
    return 0;
}
