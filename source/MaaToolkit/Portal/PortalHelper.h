#pragma once

#include <cstdint>
#include <string>

struct DBusConnection;
struct DBusMessage;

struct MaaToolkitPortalHelper
{
public:
    bool open_stream();
    bool dbus_create_session();
    bool dbus_select_sources();
    bool dbus_start_stream();
    void close_internal();

    int get_fd();
    uint32_t get_node_id() const;
    bool get_persist() const;
    void set_persist(bool enable);
    const char* get_restore_token() const;
    void set_restore_token(const char* token);

private:
    void dbus_close_object(const std::string& path, const char* interface);
    bool dbus_wait_for_signal(
        const std::string& request_path,
        uint32_t& response,
        const char* extract_key,
        std::string& out_value,
        const std::string& session_path = { });
    DBusMessage* dbus_call_pending(const char* method_name, DBusMessage* msg);
    bool dbus_open_pipewire_remote();

    DBusConnection* dbus_connection_ = nullptr;
    std::string dbus_session_handle_;
    uint32_t pipewire_node_id_ = 0;
    int pipewire_fd_ = -1;
    bool pipewire_fd_exported_ = false;
    bool persist_ = false;
    std::string restore_token_;
};
