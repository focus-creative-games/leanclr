#pragma once
#include "icall_base.h"
#include "vm/rt_managed_types.h"

namespace leanclr::icalls
{
RtResult<bool> socket_reuse(int32_t) noexcept;
RtResult<intptr_t> socket_open(int32_t af, int32_t type, int32_t protocol, int32_t* err) noexcept;
RtResultVoid socket_close(intptr_t handle, int32_t* err) noexcept;
RtResultVoid socket_listen(intptr_t handle, int32_t value, int32_t* err) noexcept;
RtResultVoid socket_shutdown(intptr_t handle, int32_t value, int32_t* err) noexcept;
RtResult<int32_t> socket_available(intptr_t handle, int32_t* err) noexcept;
RtResultVoid socket_blocking(intptr_t handle, bool blocking, int32_t* err) noexcept;
RtResultVoid socket_bind(intptr_t handle, vm::RtObject* endpoint, int32_t* err) noexcept;
RtResultVoid socket_connect(intptr_t handle, vm::RtObject* endpoint, int32_t* err, bool) noexcept;
RtResult<intptr_t> socket_accept(intptr_t handle, int32_t* err, bool) noexcept;
RtResult<vm::RtObject*> socket_local(intptr_t handle, int32_t, int32_t* err) noexcept;
RtResult<vm::RtObject*> socket_remote(intptr_t handle, int32_t, int32_t* err) noexcept;
RtResult<int32_t> socket_send(intptr_t handle, uint8_t* bytes, int32_t count, int32_t flags, int32_t* err, bool) noexcept;
RtResult<int32_t> socket_receive(intptr_t handle, uint8_t* bytes, int32_t count, int32_t flags, int32_t* err, bool) noexcept;
RtResult<bool> protocol_supported(int32_t component) noexcept;
RtResultVoid io_add(intptr_t socket_id, vm::RtObject* obj) noexcept;
RtResultVoid io_remove(intptr_t socket_id) noexcept;
RtResult<bool> socket_poll(intptr_t handle, int32_t mode, int32_t timeout, int32_t* err) noexcept;
RtResultVoid socket_get_option(intptr_t handle, int32_t level, int32_t option, vm::RtObject** val, int32_t* err) noexcept;
RtResultVoid socket_set_option(intptr_t handle, int32_t level, int32_t option, vm::RtObject* obj, vm::RtArray* bytes, int32_t value, int32_t* err) noexcept;
RtResult<vm::RtString*> win32_error_message(int32_t code) noexcept;
RtResult<int32_t> socket_receive_from(intptr_t socket_id, uint8_t* bytes, int32_t count, int32_t flags, vm::RtObject** endpoint, int32_t* err, bool) noexcept;
RtResult<int32_t> socket_send_to(intptr_t socket_id, uint8_t* bytes, int32_t count, int32_t flags, vm::RtObject* endpoint, int32_t* err, bool) noexcept;
} // namespace leanclr::icalls
