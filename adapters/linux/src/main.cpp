#include "host.hpp"

#include <memory>

int main(int argc, char** argv) {
#if GLIB_CHECK_VERSION(2, 74, 0)
    const GApplicationFlags flags = G_APPLICATION_DEFAULT_FLAGS;
#else
    const GApplicationFlags flags = G_APPLICATION_FLAGS_NONE;
#endif
    GtkApplication* application = gtk_application_new("org.serum.Reference", flags);
    std::unique_ptr<LinuxHost> host;
    g_signal_connect(
        application, "activate",
        G_CALLBACK(+[](GtkApplication* app, gpointer data) {
            auto* current = static_cast<std::unique_ptr<LinuxHost>*>(data);
            if (!*current) {
                *current = std::make_unique<LinuxHost>(app);
                (*current)->start();
            } else if ((*current)->window()) {
                gtk_window_present((*current)->window());
            }
        }),
        &host);
    g_signal_connect(
        application, "shutdown",
        G_CALLBACK(+[](GtkApplication*, gpointer data) {
            auto* current = static_cast<std::unique_ptr<LinuxHost>*>(data);
            if (*current) {
                (*current)->shutdown();
                current->reset();
            }
        }),
        &host);
    const int status = g_application_run(G_APPLICATION(application), argc, argv);
    if (host) {
        host->shutdown();
        host.reset();
    }
    g_object_unref(application);
    return status;
}
