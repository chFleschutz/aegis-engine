/// @brief Foundation module: the cross-cutting primitives every other module may use
///        (logging, flag enums, alignment, variant matching, the profiler, text search, thread checks, the job system,
///        reading a whole file and replacing one atomically).
export module aegis.core;

export import :align;
export import :file;
export import :flags;
export import :frame_clock;
export import :job_system;
export import :log;
export import :match;
export import :profiler;
export import :text;
export import :thread_check;
