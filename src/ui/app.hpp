#pragma once

#ifdef _WIN32
namespace jfps {

void focus_existing_instance();
void run_app(bool start_minimized_arg);

} // namespace jfps
#endif
