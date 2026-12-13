#include <fast_ld/core/output_engine.h>
#include <fast_ld/lto/lto_engine.h>

#include <atomic>
#include <cstdlib>
#include <cstring>
#include <mutex>

#if defined(_WIN32)
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>
#else
#include <dlfcn.h>
#include <fcntl.h>
#include <sys/stat.h>
#include <unistd.h>
#endif

namespace fast_ld::lto
{

namespace
{

// ============================================================================
// Runtime Dynamic `libLTO` C ABI Table (Matches `llvm-c/lto.h` LTO_API_VERSION 18..30)
// ============================================================================

using lto_bool_t = bool;
struct opaque_lto_module;
struct opaque_lto_codegen;
struct opaque_thinlto_codegen;
struct opaque_lto_input;

using lto_module_t = opaque_lto_module *;
using lto_code_gen_t = opaque_lto_codegen *;
using thinlto_code_gen_t = opaque_thinlto_codegen *;
using lto_input_t = opaque_lto_input *;

struct raw_lto_object_buffer
{
	char const *buffer;
	::std::size_t size;
};

constexpr unsigned LTO_SYM_DEF_MASK{0x00000700u};
constexpr unsigned LTO_SYM_DEF_REGULAR{0x00000100u};
constexpr unsigned LTO_SYM_DEF_TENTATIVE{0x00000200u};
constexpr unsigned LTO_SYM_DEF_WEAK{0x00000300u};
constexpr unsigned LTO_SYM_DEF_UNDEFINED{0x00000400u};
constexpr unsigned LTO_SYM_DEF_WEAKUNDEF{0x00000500u};

constexpr unsigned LTO_SYM_PERM_MASK{0x000000E0u};
constexpr unsigned LTO_SYM_PERM_CODE{0x000000A0u};

constexpr unsigned LTO_SYM_SCOPE_MASK{0x00003800u};
constexpr unsigned LTO_SYM_SCOPE_INTERNAL{0x00000800u};
constexpr unsigned LTO_SYM_SCOPE_HIDDEN{0x00001000u};
constexpr unsigned LTO_SYM_SCOPE_PROTECTED{0x00002000u};

constexpr unsigned LTO_SYM_COMDAT{0x00004000u};

struct liblto_vtable
{
	void *handle{};
	char const *(*get_version)(){};
	char const *(*get_error_message)(){};
	lto_bool_t (*module_is_object_file_in_memory)(void const *, ::std::size_t){};
	lto_module_t (*module_create_in_local_context)(void const *, ::std::size_t, char const *){};
	lto_module_t (*module_create_in_codegen_context)(void const *, ::std::size_t, char const *, lto_code_gen_t){};
	void (*module_dispose)(lto_module_t){};
	char const *(*module_get_target_triple)(lto_module_t){};
	unsigned (*module_get_num_symbols)(lto_module_t){};
	char const *(*module_get_symbol_name)(lto_module_t, unsigned){};
	unsigned (*module_get_symbol_attribute)(lto_module_t, unsigned){};
	lto_bool_t (*module_is_thinlto)(lto_module_t){};
	lto_input_t (*input_create)(void const *, ::std::size_t, char const *){};
	void (*input_dispose)(lto_input_t){};
	unsigned (*input_get_num_dependent_libraries)(lto_input_t){};
	char const *(*input_get_dependent_library)(lto_input_t, ::std::size_t, ::std::size_t *){};

	// Full LTO API
	lto_code_gen_t (*codegen_create_in_local_context)(){};
	void (*codegen_dispose)(lto_code_gen_t){};
	lto_bool_t (*codegen_add_module)(lto_code_gen_t, lto_module_t){};
	lto_bool_t (*codegen_set_debug_model)(lto_code_gen_t, int){};
	lto_bool_t (*codegen_set_pic_model)(lto_code_gen_t, int){};
	void (*codegen_set_cpu)(lto_code_gen_t, char const *){};
	void (*codegen_add_must_preserve_symbol)(lto_code_gen_t, char const *){};
	void const *(*codegen_compile)(lto_code_gen_t, ::std::size_t *){};
	void (*codegen_debug_options_array)(lto_code_gen_t, char const *const *, int){};

	// ThinLTO API
	thinlto_code_gen_t (*thinlto_create_codegen)(){};
	void (*thinlto_codegen_dispose)(thinlto_code_gen_t){};
	void (*thinlto_codegen_add_module)(thinlto_code_gen_t, char const *, char const *, int){};
	void (*thinlto_codegen_process)(thinlto_code_gen_t){};
	unsigned (*thinlto_module_get_num_objects)(thinlto_code_gen_t){};
	raw_lto_object_buffer (*thinlto_module_get_object)(thinlto_code_gen_t, unsigned){};
	unsigned (*thinlto_module_get_num_object_files)(thinlto_code_gen_t){};
	char const *(*thinlto_module_get_object_file)(thinlto_code_gen_t, unsigned){};
	lto_bool_t (*thinlto_codegen_set_pic_model)(thinlto_code_gen_t, int){};
	void (*thinlto_codegen_set_cpu)(thinlto_code_gen_t, char const *){};
	void (*thinlto_codegen_disable_codegen)(thinlto_code_gen_t, lto_bool_t){};
	void (*thinlto_codegen_add_must_preserve_symbol)(thinlto_code_gen_t, char const *, int){};
	void (*thinlto_codegen_add_cross_referenced_symbol)(thinlto_code_gen_t, char const *, int){};
	void (*thinlto_codegen_set_cache_dir)(thinlto_code_gen_t, char const *){};
	void (*thinlto_codegen_set_cache_size_megabytes)(thinlto_code_gen_t, unsigned){};
	void (*thinlto_codegen_set_savetemps_dir)(thinlto_code_gen_t, char const *){};
	void (*thinlto_debug_options)(char const *const *, int){};
};

[[nodiscard]] void *dyn_open(char const *path) noexcept
{
#if defined(_WIN32)
	return static_cast<void *>(::LoadLibraryA(path));
#else
	return ::dlopen(path, RTLD_LAZY | RTLD_LOCAL);
#endif
}

[[nodiscard]] void *dyn_sym(void *h, char const *sym) noexcept
{
#if defined(_WIN32)
	return reinterpret_cast<void *>(::GetProcAddress(static_cast<HMODULE>(h), sym));
#else
	return ::dlsym(h, sym);
#endif
}

template <typename FnPtr>
void bind_sym(void *h, char const *name, FnPtr &dst) noexcept
{
	dst = reinterpret_cast<FnPtr>(dyn_sym(h, name));
}

[[nodiscard]] bool populate_liblto_vtable(void *h, liblto_vtable &vt) noexcept
{
	if (h == nullptr)
	{
		return false;
	}
	vt = liblto_vtable{};
	bind_sym(h, "lto_get_version", vt.get_version);
	bind_sym(h, "lto_get_error_message", vt.get_error_message);
	bind_sym(h, "lto_module_is_object_file_in_memory", vt.module_is_object_file_in_memory);
	bind_sym(h, "lto_module_create_in_local_context", vt.module_create_in_local_context);
	bind_sym(h, "lto_module_create_in_codegen_context", vt.module_create_in_codegen_context);
	bind_sym(h, "lto_module_dispose", vt.module_dispose);
	bind_sym(h, "lto_module_get_target_triple", vt.module_get_target_triple);
	bind_sym(h, "lto_module_get_num_symbols", vt.module_get_num_symbols);
	bind_sym(h, "lto_module_get_symbol_name", vt.module_get_symbol_name);
	bind_sym(h, "lto_module_get_symbol_attribute", vt.module_get_symbol_attribute);
	bind_sym(h, "lto_module_is_thinlto", vt.module_is_thinlto);
	bind_sym(h, "lto_input_create", vt.input_create);
	bind_sym(h, "lto_input_dispose", vt.input_dispose);
	bind_sym(h, "lto_input_get_num_dependent_libraries", vt.input_get_num_dependent_libraries);
	bind_sym(h, "lto_input_get_dependent_library", vt.input_get_dependent_library);

	bind_sym(h, "lto_codegen_create_in_local_context", vt.codegen_create_in_local_context);
	bind_sym(h, "lto_codegen_dispose", vt.codegen_dispose);
	bind_sym(h, "lto_codegen_add_module", vt.codegen_add_module);
	bind_sym(h, "lto_codegen_set_debug_model", vt.codegen_set_debug_model);
	bind_sym(h, "lto_codegen_set_pic_model", vt.codegen_set_pic_model);
	bind_sym(h, "lto_codegen_set_cpu", vt.codegen_set_cpu);
	bind_sym(h, "lto_codegen_add_must_preserve_symbol", vt.codegen_add_must_preserve_symbol);
	bind_sym(h, "lto_codegen_compile", vt.codegen_compile);
	bind_sym(h, "lto_codegen_debug_options_array", vt.codegen_debug_options_array);

	bind_sym(h, "thinlto_create_codegen", vt.thinlto_create_codegen);
	bind_sym(h, "thinlto_codegen_dispose", vt.thinlto_codegen_dispose);
	bind_sym(h, "thinlto_codegen_add_module", vt.thinlto_codegen_add_module);
	bind_sym(h, "thinlto_codegen_process", vt.thinlto_codegen_process);
	bind_sym(h, "thinlto_module_get_num_objects", vt.thinlto_module_get_num_objects);
	bind_sym(h, "thinlto_module_get_object", vt.thinlto_module_get_object);
	bind_sym(h, "thinlto_module_get_num_object_files", vt.thinlto_module_get_num_object_files);
	bind_sym(h, "thinlto_module_get_object_file", vt.thinlto_module_get_object_file);
	bind_sym(h, "thinlto_codegen_set_pic_model", vt.thinlto_codegen_set_pic_model);
	bind_sym(h, "thinlto_codegen_set_cpu", vt.thinlto_codegen_set_cpu);
	bind_sym(h, "thinlto_codegen_disable_codegen", vt.thinlto_codegen_disable_codegen);
	bind_sym(h, "thinlto_codegen_add_must_preserve_symbol", vt.thinlto_codegen_add_must_preserve_symbol);
	bind_sym(h, "thinlto_codegen_add_cross_referenced_symbol", vt.thinlto_codegen_add_cross_referenced_symbol);
	bind_sym(h, "thinlto_codegen_set_cache_dir", vt.thinlto_codegen_set_cache_dir);
	bind_sym(h, "thinlto_codegen_set_cache_size_megabytes", vt.thinlto_codegen_set_cache_size_megabytes);
	bind_sym(h, "thinlto_codegen_set_savetemps_dir", vt.thinlto_codegen_set_savetemps_dir);
	bind_sym(h, "thinlto_debug_options", vt.thinlto_debug_options);

	if (vt.module_create_in_local_context == nullptr || vt.thinlto_create_codegen == nullptr ||
		vt.codegen_create_in_local_context == nullptr)
	{
		return false;
	}
	vt.handle = h;
	return true;
}

struct liblto_pool_state
{
	::std::mutex mtx{};
	liblto_vtable vts[16]{};
	::std::size_t count{};
	::std::atomic<liblto_vtable const *> active{nullptr};
	bool scanned_candidates{};
};

[[nodiscard]] liblto_pool_state &global_liblto_pool() noexcept
{
	static liblto_pool_state st{};
	return st;
}

inline constexpr char const *liblto_default_candidates[]{
#if defined(_WIN32)
	"LTO.dll",
	"libLTO.dll",
#elif defined(__APPLE__)
	"libLTO.dylib",
	"/opt/homebrew/opt/llvm/lib/libLTO.dylib",
	"/usr/local/opt/llvm/lib/libLTO.dylib",
	"/Library/Developer/CommandLineTools/usr/lib/libLTO.dylib",
#else
	"/home/macromodel/Documents/tool-chain/x86_64-linux-gnu-llvm/lib/libLTO.so",
	"libLTO.so",
	"/usr/lib/llvm-24/lib/libLTO.so",
	"/usr/lib/llvm-23/lib/libLTO.so",
	"/usr/lib/llvm-22/lib/libLTO.so",
	"/usr/lib/llvm-22/lib/libLTO.so.22.1",
	"/usr/lib/llvm-21/lib/libLTO.so",
	"/usr/lib/llvm-21/lib/libLTO.so.21.1",
	"/usr/lib/llvm-20/lib/libLTO.so",
	"/usr/lib/llvm-20/lib/libLTO.so.20.1",
	"/usr/lib/llvm-19/lib/libLTO.so",
	"/usr/lib/llvm-19/lib/libLTO.so.19.1",
	"/usr/local/llvm21/lib/libLTO.so",
	"/usr/local/llvm19/lib/libLTO.so",
	"/usr/local/lib/libLTO.so",
#endif
};

#if !defined(_WIN32)
void collect_path_liblto_candidates(::fast_ld::core::fld_vec<::fast_ld::core::fld_string> &out) noexcept
{
	char const *path_env{::std::getenv("PATH")};
	if (path_env == nullptr || path_env[0] == '\0')
	{
		return;
	}
#if defined(__APPLE__)
	constexpr ::std::string_view rel_lto{"/../lib/libLTO.dylib"};
#else
	constexpr ::std::string_view rel_lto{"/../lib/libLTO.so"};
#endif
	::std::string_view sv{path_env, ::std::strlen(path_env)};
	::std::size_t pos{};
	while (pos < sv.size() && out.size() < 8u)
	{
		::std::size_t const sep{sv.find(':', pos)};
		::std::string_view const dir{(sep == ::std::string_view::npos) ? sv.substr(pos) : sv.substr(pos, sep - pos)};
		pos = (sep == ::std::string_view::npos) ? sv.size() : (sep + 1u);
		if (dir.empty() || dir == "/usr/bin" || dir == "/bin")
		{
			continue;
		}
		auto cand{::fast_io::concat_fast_io(dir, rel_lto)};
		if (::access(cand.c_str(), R_OK) == 0)
		{
			::fast_ld::core::fld_string s{cand.data(), cand.data() + cand.size()};
			s.push_back('\0');
			out.push_back(::std::move(s));
		}
	}
}
#endif

[[nodiscard]] liblto_vtable const *load_liblto(::std::string_view explicit_path) noexcept
{
	auto &st{global_liblto_pool()};
	if (explicit_path.empty())
	{
		if (auto const *cur{st.active.load(::std::memory_order_acquire)}; cur != nullptr)
		{
			return cur;
		}
	}
	::std::lock_guard<::std::mutex> lk{st.mtx};
	if (!explicit_path.empty() && st.count < 16u)
	{
		::fast_ld::core::fld_string p{explicit_path.data(), explicit_path.data() + explicit_path.size()};
		p.push_back('\0');
		if (void *h{dyn_open(p.data())}; h != nullptr)
		{
			if (populate_liblto_vtable(h, st.vts[st.count]))
			{
				auto const *res{__builtin_addressof(st.vts[st.count++])};
				st.active.store(res, ::std::memory_order_release);
				return res;
			}
		}
	}
	if (auto const *cur{st.active.load(::std::memory_order_relaxed)}; cur != nullptr)
	{
		return cur;
	}
	for (char const *env_name : {"FAST_LD_LIBLTO", "FAST_LD_LIBLTO_PATH"})
	{
		if (char const *env_p{::std::getenv(env_name)}; env_p != nullptr && env_p[0] != '\0' && st.count < 16u)
		{
			if (void *h{dyn_open(env_p)}; h != nullptr && populate_liblto_vtable(h, st.vts[st.count]))
			{
				auto const *res{__builtin_addressof(st.vts[st.count++])};
				st.active.store(res, ::std::memory_order_release);
				return res;
			}
		}
	}
#if !defined(_WIN32)
	{
		::fast_ld::core::fld_vec<::fast_ld::core::fld_string> path_cands{};
		collect_path_liblto_candidates(path_cands);
		for (auto const &pc : path_cands)
		{
			if (st.count >= 16u)
			{
				break;
			}
			if (void *h{dyn_open(pc.data())}; h != nullptr && populate_liblto_vtable(h, st.vts[st.count]))
			{
				auto const *res{__builtin_addressof(st.vts[st.count++])};
				st.active.store(res, ::std::memory_order_release);
				return res;
			}
		}
	}
#endif
	for (char const *c : liblto_default_candidates)
	{
		if (st.count >= 16u)
		{
			break;
		}
		if (void *h{dyn_open(c)}; h != nullptr && populate_liblto_vtable(h, st.vts[st.count]))
		{
			auto const *res{__builtin_addressof(st.vts[st.count++])};
			st.active.store(res, ::std::memory_order_release);
			return res;
		}
	}
	return nullptr;
}

/// @brief Automatic failover when the primary `libLTO` lacks a cross-target backend (e.g. `wasm32`, `ppc64`, `s390x`)!
[[nodiscard]] liblto_vtable const *failover_liblto_for_module(
	::std::byte const *data,
	::std::size_t size,
	char const *id_cstr,
	lto_module_t &out_mod) noexcept
{
	auto &st{global_liblto_pool()};
	::std::lock_guard<::std::mutex> lk{st.mtx};
	// 1. Check already-loaded libLTO handles first:
	for (::std::size_t i{}; i != st.count; ++i)
	{
		if (st.vts[i].module_create_in_local_context == nullptr)
		{
			continue;
		}
		if (lto_module_t m{st.vts[i].module_create_in_local_context(data, size, id_cstr)}; m != nullptr)
		{
			out_mod = m;
			auto const *winner{__builtin_addressof(st.vts[i])};
			st.active.store(winner, ::std::memory_order_release);
			return winner;
		}
	}
	// 2. Lazily probe PATH-discovered & remaining default candidates one-by-one and stop IMMEDIATELY on first match:
	auto try_open_and_probe = [&](char const *c) noexcept -> liblto_vtable const * {
		if (st.count >= 16u)
		{
			return nullptr;
		}
		void *h{dyn_open(c)};
		if (h == nullptr)
		{
			return nullptr;
		}
		for (::std::size_t i{}; i != st.count; ++i)
		{
			if (st.vts[i].handle == h)
			{
				return nullptr;
			}
		}
		::std::size_t const slot_idx{st.count++};
		if (!populate_liblto_vtable(h, st.vts[slot_idx]) || st.vts[slot_idx].module_create_in_local_context == nullptr)
		{
			return nullptr;
		}
		if (lto_module_t m{st.vts[slot_idx].module_create_in_local_context(data, size, id_cstr)}; m != nullptr)
		{
			out_mod = m;
			auto const *winner{__builtin_addressof(st.vts[slot_idx])};
			st.active.store(winner, ::std::memory_order_release);
			return winner;
		}
		return nullptr;
	};
#if !defined(_WIN32)
	{
		::fast_ld::core::fld_vec<::fast_ld::core::fld_string> path_cands{};
		collect_path_liblto_candidates(path_cands);
		for (auto const &pc : path_cands)
		{
			if (auto const *w{try_open_and_probe(pc.data())}; w != nullptr)
			{
				return w;
			}
		}
	}
#endif
	for (char const *c : liblto_default_candidates)
	{
		if (auto const *w{try_open_and_probe(c)}; w != nullptr)
		{
			return w;
		}
	}
	return nullptr;
}

void ensure_dir_exists(::std::string_view dir_sv) noexcept
{
	if (dir_sv.empty())
	{
		return;
	}
	::fast_ld::core::fld_string p{dir_sv.data(), dir_sv.data() + dir_sv.size()};
	p.push_back('\0');
#if defined(_WIN32)
	(void)::CreateDirectoryA(p.data(), nullptr);
#else
	(void)::mkdir(p.data(), 0755);
#endif
}

[[nodiscard]] ::std::string_view apply_prefix_suffix_transform(
	::std::string_view id,
	lto_options const &opts,
	::fast_ld::core::concurrent_bump_arena &arena) noexcept
{
	::fast_ld::core::fld_string s{id.data(), id.data() + id.size()};
	if (!opts.thinlto_obj_suffix_old.empty() &&
		s.size() >= opts.thinlto_obj_suffix_old.size() &&
		::std::string_view{s.data() + s.size() - opts.thinlto_obj_suffix_old.size(),
						   opts.thinlto_obj_suffix_old.size()} == opts.thinlto_obj_suffix_old)
	{
		s.resize(s.size() - opts.thinlto_obj_suffix_old.size());
		s.append(opts.thinlto_obj_suffix_new.data(),
				 opts.thinlto_obj_suffix_new.data() + opts.thinlto_obj_suffix_new.size());
	}
	if (!opts.thinlto_prefix_old.empty() &&
		s.size() >= opts.thinlto_prefix_old.size() &&
		::std::string_view{s.data(), opts.thinlto_prefix_old.size()} == opts.thinlto_prefix_old)
	{
		::fast_ld::core::fld_string replaced{
			opts.thinlto_prefix_new.data(),
			opts.thinlto_prefix_new.data() + opts.thinlto_prefix_new.size()};
		replaced.append(s.data() + opts.thinlto_prefix_old.size(), s.data() + s.size());
		s = ::std::move(replaced);
	}
	return arena.intern_string(::std::string_view{s.data(), s.size()});
}

} // namespace

bool is_llvm_bitcode_buffer(::std::byte const *data, ::std::size_t size) noexcept
{
	if (size < 4u || data == nullptr)
	{
		return false;
	}
	auto const *u{reinterpret_cast<::std::uint8_t const *>(data)};
	return (u[0] == 'B' && u[1] == 'C' && u[2] == 0xC0u && u[3] == 0xDEu) ||
		   (u[0] == 0xDEu && u[1] == 0xC0u && u[2] == 0x17u && u[3] == 0x0Bu);
}

bool is_native_liblto_available(::std::string_view explicit_path) noexcept
{
	return load_liblto(explicit_path) != nullptr;
}

bool inspect_bitcode_module(
	::std::byte const *data,
	::std::size_t size,
	::std::string_view identifier,
	::fast_ld::core::concurrent_bump_arena &arena,
	bitcode_module_info &out_info,
	link_diagnostic &diag,
	::std::string_view explicit_liblto_path) noexcept
{
	auto const *vt{load_liblto(explicit_liblto_path)};
	if (vt == nullptr) [[unlikely]]
	{
		diag.code = errc::lto_error;
		diag.message = ::fast_io::concat_fast_io(
			"fast_ld: failed to locate libLTO shared library for LLVM bitcode input: ", identifier);
		return false;
	}

	::std::string_view const interned_id{arena.intern_string(identifier)};
	out_info.identifier = interned_id;
	out_info.bitcode_data = data;
	out_info.bitcode_size = size;
	out_info.symbols.clear();
	out_info.dependent_libs.clear();

	lto_module_t mod{vt->module_create_in_local_context(data, size, interned_id.data())};
	if (mod == nullptr && explicit_liblto_path.empty())
	{
		if (auto const *alt_vt{failover_liblto_for_module(data, size, interned_id.data(), mod)}; alt_vt != nullptr)
		{
			vt = alt_vt;
		}
	}
	if (mod == nullptr) [[unlikely]]
	{
		char const *err{vt->get_error_message != nullptr ? vt->get_error_message() : "unknown bitcode error"};
		diag.code = errc::lto_error;
		diag.message = ::fast_io::concat_fast_io(
			"fast_ld: libLTO failed to parse bitcode '", identifier, "': ",
			::fast_io::mnp::os_c_str(err != nullptr ? err : "unknown"));
		return false;
	}

	if (vt->module_get_target_triple != nullptr)
	{
		if (char const *tr{vt->module_get_target_triple(mod)}; tr != nullptr)
		{
			out_info.target_triple = arena.intern_string(::std::string_view{tr, ::std::strlen(tr)});
		}
	}
	out_info.is_thinlto = (vt->module_is_thinlto != nullptr) ? vt->module_is_thinlto(mod) : false;

	unsigned const nsyms{vt->module_get_num_symbols(mod)};
	out_info.symbols.reserve(nsyms);
	for (unsigned i{}; i != nsyms; ++i)
	{
		char const *nm{vt->module_get_symbol_name(mod, i)};
		if (nm == nullptr || nm[0] == '\0')
		{
			continue;
		}
		unsigned const attr{vt->module_get_symbol_attribute(mod, i)};
		unsigned const scope{attr & LTO_SYM_SCOPE_MASK};
		if (scope == LTO_SYM_SCOPE_INTERNAL)
		{
			continue;
		}
		bitcode_symbol sym{};
		sym.name = arena.intern_string(::std::string_view{nm, ::std::strlen(nm)});
		switch (attr & LTO_SYM_DEF_MASK)
		{
		case LTO_SYM_DEF_REGULAR:
			sym.def_kind = sym_def_kind::regular_def;
			break;
		case LTO_SYM_DEF_WEAK:
			sym.def_kind = sym_def_kind::weak_def;
			break;
		case LTO_SYM_DEF_TENTATIVE:
			sym.def_kind = sym_def_kind::tentative_common;
			break;
		case LTO_SYM_DEF_WEAKUNDEF:
			sym.def_kind = sym_def_kind::weak_undefined;
			break;
		case LTO_SYM_DEF_UNDEFINED:
		default:
			sym.def_kind = sym_def_kind::undefined;
			break;
		}
		if (scope == LTO_SYM_SCOPE_HIDDEN)
		{
			sym.visibility = sym_visibility::hidden_vis;
		}
		else if (scope == LTO_SYM_SCOPE_PROTECTED)
		{
			sym.visibility = sym_visibility::protected_vis;
		}
		else
		{
			sym.visibility = sym_visibility::default_vis;
		}
		sym.is_code = ((attr & LTO_SYM_PERM_MASK) == LTO_SYM_PERM_CODE);
		sym.is_comdat = ((attr & LTO_SYM_COMDAT) != 0u);
		out_info.symbols.push_back(sym);
	}
	vt->module_dispose(mod);

	if (vt->input_create != nullptr && vt->input_dispose != nullptr &&
		vt->input_get_num_dependent_libraries != nullptr && vt->input_get_dependent_library != nullptr)
	{
		if (lto_input_t inp{vt->input_create(data, size, interned_id.data())}; inp != nullptr)
		{
			unsigned const ndep{vt->input_get_num_dependent_libraries(inp)};
			for (unsigned i{}; i != ndep; ++i)
			{
				::std::size_t dep_len{};
				if (char const *dep{vt->input_get_dependent_library(inp, i, __builtin_addressof(dep_len))};
					dep != nullptr && dep_len != 0u)
				{
					out_info.dependent_libs.push_back(arena.intern_string(::std::string_view{dep, dep_len}));
				}
			}
			vt->input_dispose(inp);
		}
	}
	return true;
}

bool inspect_bitcode_modules_parallel(
	::fast_ld::core::linker_thread_pool &pool,
	bitcode_module_info *modules,
	::std::size_t num_modules,
	::fast_ld::core::concurrent_bump_arena &arena,
	link_diagnostic &diag,
	::std::string_view explicit_liblto_path) noexcept
{
	if (num_modules == 0u)
	{
		return true;
	}
	if (load_liblto(explicit_liblto_path) == nullptr) [[unlikely]]
	{
		diag.code = errc::lto_error;
		diag.message = ::fast_io::concat_fast_io("fast_ld: failed to dynamically load libLTO");
		return false;
	}
	// Run `modules[0]` single-threaded first so upstream `libLTO`'s internal `lto_initialize()` (`static bool initialized`)
	// and target failover complete race-free once; then inspect `modules[1 .. num_modules)` in parallel across all cores
	// (each `lto_module_create_in_local_context` allocates its own isolated `LLVMContext`)!
	if (!inspect_bitcode_module(modules[0].bitcode_data,
								modules[0].bitcode_size,
								modules[0].identifier,
								arena,
								modules[0],
								diag,
								explicit_liblto_path))
	{
		return false;
	}
	if (num_modules <= 1u)
	{
		return true;
	}
	::std::atomic<bool> any_failed{false};
	::std::mutex diag_mtx{};
	pool.parallel_for_index(num_modules - 1u, [&](::std::size_t idx, ::std::size_t) noexcept {
		if (any_failed.load(::std::memory_order_relaxed))
		{
			return;
		}
		::std::size_t const i{idx + 1u};
		link_diagnostic ldiag{};
		if (!inspect_bitcode_module(modules[i].bitcode_data,
									modules[i].bitcode_size,
									modules[i].identifier,
									arena,
									modules[i],
									ldiag,
									explicit_liblto_path))
		{
			if (!any_failed.exchange(true, ::std::memory_order_acq_rel))
			{
				::std::lock_guard<::std::mutex> lk{diag_mtx};
				diag = ::std::move(ldiag);
			}
		}
	});
	return !any_failed.load(::std::memory_order_acquire);
}

bool compile_lto_modules(
	::fast_ld::core::linker_thread_pool &pool,
	bitcode_module_info const *modules,
	::std::size_t num_modules,
	::std::string_view const *preserved_symbols,
	::std::size_t num_preserved_symbols,
	::std::string_view const *cross_ref_symbols,
	::std::size_t num_cross_ref_symbols,
	lto_options const &opts,
	::fast_ld::core::concurrent_bump_arena &arena,
	::fast_ld::core::fld_vec<generated_native_object> &out_objects,
	link_diagnostic &diag) noexcept
{
	(void)pool;
	out_objects.clear();
	if (num_modules == 0u)
	{
		return true;
	}

	auto const *vt{load_liblto(opts.explicit_liblto_path)};
	if (vt == nullptr) [[unlikely]]
	{
		diag.code = errc::lto_error;
		diag.message = ::fast_io::concat_fast_io("fast_ld: libLTO not available for LTO compilation");
		return false;
	}

	::fast_ld::core::fld_vec<bitcode_module_info const *> thin_mods{};
	::fast_ld::core::fld_vec<bitcode_module_info const *> full_mods{};
	for (::std::size_t i{}; i != num_modules; ++i)
	{
		if (modules[i].is_thinlto)
		{
			thin_mods.push_back(__builtin_addressof(modules[i]));
		}
		else
		{
			full_mods.push_back(__builtin_addressof(modules[i]));
		}
	}

	static ::std::once_flag debug_opts_once{};
	if (!opts.mllvm_opts.empty() && vt->thinlto_debug_options != nullptr)
	{
		::std::call_once(debug_opts_once, [&]() noexcept {
			::fast_ld::core::fld_vec<char const *> argv{};
			argv.reserve(opts.mllvm_opts.size());
			for (::std::string_view sv : opts.mllvm_opts)
			{
				argv.push_back(arena.intern_string(sv).data());
			}
			vt->thinlto_debug_options(argv.data(), static_cast<int>(argv.size()));
		});
	}

	// 1. Native ThinLTO (`thinlto_create_codegen` runs LLVM's multi-threaded ThinLTO backend + persistent cache!)
	if (!thin_mods.empty())
	{
		thinlto_code_gen_t tcg{vt->thinlto_create_codegen()};
		if (tcg == nullptr) [[unlikely]]
		{
			diag.code = errc::lto_error;
			diag.message = ::fast_io::concat_fast_io("fast_ld: thinlto_create_codegen() failed");
			return false;
		}

		if (vt->thinlto_codegen_set_pic_model != nullptr)
		{
			(void)vt->thinlto_codegen_set_pic_model(tcg, static_cast<int>(opts.pic));
		}
		if (!opts.cpu.empty() && vt->thinlto_codegen_set_cpu != nullptr)
		{
			vt->thinlto_codegen_set_cpu(tcg, arena.intern_string(opts.cpu).data());
		}
		if (!opts.save_temps_dir.empty() && vt->thinlto_codegen_set_savetemps_dir != nullptr)
		{
			ensure_dir_exists(opts.save_temps_dir);
			vt->thinlto_codegen_set_savetemps_dir(tcg, arena.intern_string(opts.save_temps_dir).data());
		}
		if (!opts.thinlto_cache_dir.empty() && vt->thinlto_codegen_set_cache_dir != nullptr)
		{
			ensure_dir_exists(opts.thinlto_cache_dir);
			vt->thinlto_codegen_set_cache_dir(tcg, arena.intern_string(opts.thinlto_cache_dir).data());
			if (opts.thinlto_cache_max_mb != 0u && vt->thinlto_codegen_set_cache_size_megabytes != nullptr)
			{
				vt->thinlto_codegen_set_cache_size_megabytes(tcg, opts.thinlto_cache_max_mb);
			}
		}
		if (opts.thinlto_index_only && vt->thinlto_codegen_disable_codegen != nullptr)
		{
			vt->thinlto_codegen_disable_codegen(tcg, true);
		}

		for (::std::size_t i{}; i != thin_mods.size(); ++i)
		{
			auto const *m{thin_mods[i]};
			// Ensure unique module identifier even when two archives contain same-named members:
			::fast_ld::core::fld_string uid_str{};
			if (opts.thinlto_index_only)
			{
				::std::string_view const mapped_id{apply_prefix_suffix_transform(m->identifier, opts, arena)};
				uid_str.assign(::fast_io::containers::basic_string_view<char>{mapped_id.data(), mapped_id.size()});
			}
			else
			{
				uid_str = ::fast_io::concat_fast_io(m->identifier, "#", i);
			}
			::std::string_view const uid{arena.intern_string(::std::string_view{uid_str.data(), uid_str.size()})};
			vt->thinlto_codegen_add_module(
				tcg,
				uid.data(),
				reinterpret_cast<char const *>(m->bitcode_data),
				static_cast<int>(m->bitcode_size));
		}

		if (vt->thinlto_codegen_add_must_preserve_symbol != nullptr)
		{
			for (::std::size_t i{}; i != num_preserved_symbols; ++i)
			{
				::std::string_view const s{preserved_symbols[i]};
				if (!s.empty())
				{
					vt->thinlto_codegen_add_must_preserve_symbol(tcg, s.data(), static_cast<int>(s.size()));
				}
			}
		}
		if (vt->thinlto_codegen_add_cross_referenced_symbol != nullptr)
		{
			for (::std::size_t i{}; i != num_cross_ref_symbols; ++i)
			{
				::std::string_view const s{cross_ref_symbols[i]};
				if (!s.empty())
				{
					vt->thinlto_codegen_add_cross_referenced_symbol(tcg, s.data(), static_cast<int>(s.size()));
				}
			}
		}

		vt->thinlto_codegen_process(tcg);

		if (opts.thinlto_index_only)
		{
			if (!opts.thinlto_index_only_rsp.empty())
			{
#if defined(__cpp_exceptions)
				try
#endif
				{
					::fast_io::obuf_file rsp_out{
						opts.thinlto_index_only_rsp,
						::fast_io::open_mode::out | ::fast_io::open_mode::follow};
					for (auto const *m : thin_mods)
					{
						::std::string_view const mapped{apply_prefix_suffix_transform(m->identifier, opts, arena)};
						::fast_io::io::println(rsp_out, mapped);
					}
				}
#if defined(__cpp_exceptions)
				catch (::fast_io::error)
				{
				}
#endif
			}
#if defined(__SANITIZE_ADDRESS__)
			vt->thinlto_codegen_dispose(tcg);
#else
			if (!::fast_ld::core::cli_fast_exit_enabled())
			{
				vt->thinlto_codegen_dispose(tcg);
			}
#endif
			return true;
		}

		unsigned const nobj{vt->thinlto_module_get_num_objects(tcg)};
		if (nobj != 0u)
		{
			::fast_ld::core::fld_vec<generated_native_object> slots(nobj);
			pool.parallel_for_index(nobj, [&](::std::size_t i, ::std::size_t) noexcept {
				raw_lto_object_buffer const buf{vt->thinlto_module_get_object(tcg, static_cast<unsigned>(i))};
				if (buf.buffer == nullptr || buf.size == 0u)
				{
					return;
				}
				::std::byte *copied{arena.allocate_bytes(buf.size, 16u)};
				__builtin_memcpy(copied, buf.buffer, buf.size);
				auto const name_str{::fast_io::concat_fast_io("<thinlto-", i, ".o>")};
				slots[i] = generated_native_object{
					arena.intern_string(::std::string_view{name_str.data(), name_str.size()}),
					copied,
					buf.size};
			});
			for (auto const &g : slots)
			{
				if (g.data != nullptr && g.size != 0u)
				{
					out_objects.push_back(g);
				}
			}
		}
		else if (vt->thinlto_module_get_num_object_files != nullptr &&
				 vt->thinlto_module_get_object_file != nullptr)
		{
			unsigned const nfiles{vt->thinlto_module_get_num_object_files(tcg)};
			::fast_ld::core::fld_vec<generated_native_object> slots(nfiles);
			pool.parallel_for_index(nfiles, [&](::std::size_t i, ::std::size_t) noexcept {
				char const *fpath{vt->thinlto_module_get_object_file(tcg, static_cast<unsigned>(i))};
				if (fpath == nullptr || fpath[0] == '\0')
				{
					return;
				}
#if defined(__cpp_exceptions)
				try
#endif
				{
#if !defined(_WIN32)
					::fast_io::posix_file pf{
						::fast_io::mnp::os_c_str(fpath),
						::fast_io::open_mode::in | ::fast_io::open_mode::follow};
					struct ::stat st{};
					if (::fast_io::noexcept_call(::fstat, pf.native_handle(), __builtin_addressof(st)) == 0 &&
						st.st_size > 0)
					{
						::std::size_t const fsz{static_cast<::std::size_t>(st.st_size)};
						::std::byte *copied{arena.allocate_bytes(fsz, 16u)};
						::fast_io::operations::decay::read_all_bytes_decay(
							::fast_io::posix_io_observer{pf.native_handle()}, copied, copied + fsz);
						slots[i] = generated_native_object{
							arena.intern_string(::std::string_view{fpath, ::std::strlen(fpath)}),
							copied,
							fsz};
					}
#else
					::fast_io::native_file_loader fl{
						::fast_io::mnp::os_c_str(fpath),
						::fast_io::open_mode::in | ::fast_io::open_mode::follow};
					if (fl.size() != 0u)
					{
						::std::byte *copied{arena.allocate_bytes(fl.size(), 16u)};
						__builtin_memcpy(copied, fl.data(), fl.size());
						slots[i] = generated_native_object{
							arena.intern_string(::std::string_view{fpath, ::std::strlen(fpath)}),
							copied,
							fl.size()};
					}
#endif
				}
#if defined(__cpp_exceptions)
				catch (::fast_io::error)
				{
				}
#endif
			});
			for (auto const &g : slots)
			{
				if (g.data != nullptr && g.size != 0u)
				{
					out_objects.push_back(g);
				}
			}
		}
#if defined(__SANITIZE_ADDRESS__)
		vt->thinlto_codegen_dispose(tcg);
#else
		if (!::fast_ld::core::cli_fast_exit_enabled())
		{
			vt->thinlto_codegen_dispose(tcg);
		}
#endif
	}

	// 2. Full LTO (`-flto` / `-flto=full`)
	if (!full_mods.empty() && !opts.thinlto_index_only)
	{
		lto_code_gen_t cg{vt->codegen_create_in_local_context()};
		if (cg == nullptr) [[unlikely]]
		{
			diag.code = errc::lto_error;
			diag.message = ::fast_io::concat_fast_io("fast_ld: lto_codegen_create_in_local_context() failed");
			return false;
		}
		if (vt->codegen_set_pic_model != nullptr)
		{
			(void)vt->codegen_set_pic_model(cg, static_cast<int>(opts.pic));
		}
		if (vt->codegen_set_debug_model != nullptr)
		{
			(void)vt->codegen_set_debug_model(cg, opts.emit_debug_info ? 1 : 0);
		}
		if (!opts.cpu.empty() && vt->codegen_set_cpu != nullptr)
		{
			vt->codegen_set_cpu(cg, arena.intern_string(opts.cpu).data());
		}

		for (auto const *m : full_mods)
		{
			::std::string_view const id{arena.intern_string(m->identifier)};
			lto_module_t cmod{vt->module_create_in_codegen_context(m->bitcode_data, m->bitcode_size, id.data(), cg)};
			if (cmod == nullptr || vt->codegen_add_module(cg, cmod)) [[unlikely]]
			{
				char const *err{vt->get_error_message != nullptr ? vt->get_error_message() : "LTO merge failed"};
				diag.code = errc::lto_error;
				diag.message = ::fast_io::concat_fast_io(
					"fast_ld: Full LTO module merge failed for '", id, "': ",
					::fast_io::mnp::os_c_str(err != nullptr ? err : "error"));
				if (cmod != nullptr)
				{
					vt->module_dispose(cmod);
				}
				vt->codegen_dispose(cg);
				return false;
			}
			vt->module_dispose(cmod);
		}

		if (vt->codegen_add_must_preserve_symbol != nullptr)
		{
			for (::std::size_t i{}; i != num_preserved_symbols; ++i)
			{
				::std::string_view const s{preserved_symbols[i]};
				if (!s.empty())
				{
					vt->codegen_add_must_preserve_symbol(cg, arena.intern_string(s).data());
				}
			}
		}

		::std::size_t out_len{};
		void const *compiled{vt->codegen_compile(cg, __builtin_addressof(out_len))};
		if (compiled == nullptr || out_len == 0u) [[unlikely]]
		{
			char const *err{vt->get_error_message != nullptr ? vt->get_error_message() : "codegen failed"};
			diag.code = errc::lto_error;
			diag.message = ::fast_io::concat_fast_io(
				"fast_ld: Full LTO codegen failed: ", ::fast_io::mnp::os_c_str(err != nullptr ? err : "error"));
			vt->codegen_dispose(cg);
			return false;
		}
		::std::byte *copied{arena.allocate_bytes(out_len, 16u)};
		__builtin_memcpy(copied, compiled, out_len);
		out_objects.push_back(generated_native_object{"<full-lto.o>", copied, out_len});
		vt->codegen_dispose(cg);
	}

	return true;
}

// ============================================================================
// GNU `ld` `plugin-api.h` Host (`liblto_plugin.so` / `LLVMgold.so`)
// ============================================================================

namespace
{

constexpr int LDPS_OK{0};
constexpr int LDPS_BAD_HANDLE{2};

constexpr int LDPT_NULL{0};
constexpr int LDPT_API_VERSION{1};
constexpr int LDPT_LINKER_OUTPUT{3};
constexpr int LDPT_OPTION{4};
constexpr int LDPT_REGISTER_CLAIM_FILE_HOOK{5};
constexpr int LDPT_REGISTER_ALL_SYMBOLS_READ_HOOK{6};
constexpr int LDPT_REGISTER_CLEANUP_HOOK{7};
constexpr int LDPT_ADD_SYMBOLS{8};
constexpr int LDPT_GET_SYMBOLS{9};
constexpr int LDPT_ADD_INPUT_FILE{10};
constexpr int LDPT_MESSAGE{11};
constexpr int LDPT_GET_INPUT_FILE{12};
constexpr int LDPT_RELEASE_INPUT_FILE{13};
constexpr int LDPT_ADD_INPUT_LIBRARY{14};
constexpr int LDPT_OUTPUT_NAME{15};
constexpr int LDPT_GET_VIEW{18};
constexpr int LDPT_GET_SYMBOLS_V2{25};
constexpr int LDPT_GET_SYMBOLS_V3{28};
constexpr int LDPT_ADD_SYMBOLS_V2{33};

constexpr int LDPK_DEF{0};
constexpr int LDPK_WEAKDEF{1};
constexpr int LDPK_UNDEF{2};
constexpr int LDPK_WEAKUNDEF{3};
constexpr int LDPK_COMMON{4};

[[maybe_unused]] constexpr int LDPV_DEFAULT{0};
constexpr int LDPV_PROTECTED{1};
constexpr int LDPV_INTERNAL{2};
constexpr int LDPV_HIDDEN{3};

struct ld_plugin_input_file
{
	char const *name;
	int fd;
	::std::ptrdiff_t offset;
	::std::ptrdiff_t filesize;
	void *handle;
};

struct ld_plugin_symbol
{
	char *name;
	char *version;
	int def;
	int visibility;
	::std::uint64_t size;
	char *comdat_key;
	int resolution;
};

struct ld_plugin_tv
{
	int tv_tag;
	union
	{
		int tv_val;
		char const *tv_string;
		void *tv_ptr;
	} tv_u;
};

using claim_file_handler_t = int (*)(ld_plugin_input_file const *, int *);
using all_symbols_read_handler_t = int (*)();
using cleanup_handler_t = int (*)();
using onload_fn_t = int (*)(ld_plugin_tv *);

struct gnu_plugin_global_state
{
	::std::mutex mtx{};
	void *dl_handle{};
	claim_file_handler_t claim_hook{};
	all_symbols_read_handler_t all_syms_hook{};
	cleanup_handler_t cleanup_hook{};
	::fast_ld::core::concurrent_bump_arena *arena{};
	gnu_plugin_input const *inputs{};
	::std::size_t num_inputs{};
	::fast_ld::core::fld_vec<::fast_ld::core::fld_vec<bitcode_symbol>> claimed_syms{};
	::fast_ld::core::fld_vec<::std::size_t> handle_to_claimed_ord{};
	gnu_plugin_symbol_resolution const *const *resolutions{};
	::std::size_t const *resolution_counts{};
	::fast_ld::core::fld_vec<::std::string_view> added_files{};
	::fast_ld::core::fld_vec<::std::string_view> added_libs{};
#if !defined(_WIN32)
	::fast_ld::core::fld_vec<int> open_fds{};
#endif
};

gnu_plugin_global_state g_plugin{};

int cb_register_claim_file(claim_file_handler_t fn) noexcept
{
	g_plugin.claim_hook = fn;
	return LDPS_OK;
}
int cb_register_all_symbols_read(all_symbols_read_handler_t fn) noexcept
{
	g_plugin.all_syms_hook = fn;
	return LDPS_OK;
}
int cb_register_cleanup(cleanup_handler_t fn) noexcept
{
	g_plugin.cleanup_hook = fn;
	return LDPS_OK;
}
int cb_message(int, char const *, ...) noexcept
{
	return LDPS_OK;
}

int cb_add_symbols(void *handle, int nsyms, ld_plugin_symbol const *syms) noexcept
{
	auto const idx{reinterpret_cast<::std::uintptr_t>(handle) - 1u};
	if (idx >= g_plugin.num_inputs || g_plugin.arena == nullptr)
	{
		return LDPS_BAD_HANDLE;
	}
	auto &dst{g_plugin.claimed_syms[idx]};
	dst.clear();
	for (int i{}; i < nsyms; ++i)
	{
		if (syms[i].name == nullptr)
		{
			continue;
		}
		bitcode_symbol bs{};
		bs.name = g_plugin.arena->intern_string(::std::string_view{syms[i].name, ::std::strlen(syms[i].name)});
		int const sym_def{
			(::std::endian::native == ::std::endian::big)
				? static_cast<int>((static_cast<unsigned>(syms[i].def) >> 24u) & 0xFFu)
				: static_cast<int>(static_cast<unsigned>(syms[i].def) & 0xFFu)};
		switch (sym_def)
		{
		case LDPK_DEF:
			bs.def_kind = sym_def_kind::regular_def;
			break;
		case LDPK_WEAKDEF:
			bs.def_kind = sym_def_kind::weak_def;
			break;
		case LDPK_COMMON:
			bs.def_kind = sym_def_kind::tentative_common;
			break;
		case LDPK_WEAKUNDEF:
			bs.def_kind = sym_def_kind::weak_undefined;
			break;
		case LDPK_UNDEF:
		default:
			bs.def_kind = sym_def_kind::undefined;
			break;
		}
		if (syms[i].visibility == LDPV_HIDDEN)
		{
			bs.visibility = sym_visibility::hidden_vis;
		}
		else if (syms[i].visibility == LDPV_PROTECTED)
		{
			bs.visibility = sym_visibility::protected_vis;
		}
		else if (syms[i].visibility == LDPV_INTERNAL)
		{
			bs.visibility = sym_visibility::internal_vis;
		}
		else
		{
			bs.visibility = sym_visibility::default_vis;
		}
		bs.is_comdat = (syms[i].comdat_key != nullptr);
		dst.push_back(bs);
	}
	return LDPS_OK;
}

int cb_get_symbols(void *handle, int nsyms, ld_plugin_symbol *syms) noexcept
{
	auto const idx{reinterpret_cast<::std::uintptr_t>(handle) - 1u};
	if (idx >= g_plugin.handle_to_claimed_ord.size())
	{
		return LDPS_BAD_HANDLE;
	}
	::std::size_t const ord{g_plugin.handle_to_claimed_ord[idx]};
	if (g_plugin.resolutions == nullptr || ord == static_cast<::std::size_t>(-1))
	{
		return LDPS_BAD_HANDLE;
	}
	auto const *res{g_plugin.resolutions[ord]};
	::std::size_t const cnt{g_plugin.resolution_counts[ord]};
	for (int i{}; i < nsyms; ++i)
	{
		if (static_cast<::std::size_t>(i) < cnt)
		{
			syms[i].resolution = res[i].ldpr_resolution;
		}
	}
	return LDPS_OK;
}

int cb_get_view(void *handle, void const **viewp) noexcept
{
	auto const idx{reinterpret_cast<::std::uintptr_t>(handle) - 1u};
	if (idx >= g_plugin.num_inputs)
	{
		return LDPS_BAD_HANDLE;
	}
	*viewp = g_plugin.inputs[idx].data;
	return LDPS_OK;
}

int cb_get_input_file(void *handle, ld_plugin_input_file *file) noexcept
{
	auto const idx{reinterpret_cast<::std::uintptr_t>(handle) - 1u};
	if (idx >= g_plugin.num_inputs)
	{
		return LDPS_BAD_HANDLE;
	}
	auto const &inp{g_plugin.inputs[idx]};
	::std::string_view const p{g_plugin.arena->intern_string(inp.path)};
	file->name = p.data();
	file->handle = handle;
	file->offset = static_cast<::std::ptrdiff_t>(inp.is_archive_member ? inp.archive_offset : 0u);
	file->filesize = static_cast<::std::ptrdiff_t>(inp.size);
	file->fd = -1;
#if !defined(_WIN32)
	int const fd{::open(p.data(), O_RDONLY)};
	if (fd >= 0)
	{
		file->fd = fd;
		g_plugin.open_fds.push_back(fd);
	}
#endif
	return LDPS_OK;
}

int cb_release_input_file(void *) noexcept
{
#if !defined(_WIN32)
	for (int fd : g_plugin.open_fds)
	{
		if (fd >= 0)
		{
			::close(fd);
		}
	}
	g_plugin.open_fds.clear();
#endif
	return LDPS_OK;
}

int cb_add_input_file(char const *pathname) noexcept
{
	if (pathname != nullptr && g_plugin.arena != nullptr)
	{
		g_plugin.added_files.push_back(
			g_plugin.arena->intern_string(::std::string_view{pathname, ::std::strlen(pathname)}));
	}
	return LDPS_OK;
}

int cb_add_input_library(char const *libname) noexcept
{
	if (libname != nullptr && g_plugin.arena != nullptr)
	{
		g_plugin.added_libs.push_back(
			g_plugin.arena->intern_string(::std::string_view{libname, ::std::strlen(libname)}));
	}
	return LDPS_OK;
}

} // namespace

bool gnu_plugin_claim_files(
	::std::string_view plugin_so_path,
	::std::string_view const *plugin_opts,
	::std::size_t num_plugin_opts,
	::std::int32_t ldpo_output_kind,
	::std::string_view output_name,
	gnu_plugin_input const *inputs,
	::std::size_t num_inputs,
	::fast_ld::core::concurrent_bump_arena &arena,
	::fast_ld::core::fld_vec<bool> &out_claimed,
	::fast_ld::core::fld_vec<::fast_ld::core::fld_vec<bitcode_symbol>> &out_symbols,
	link_diagnostic &diag) noexcept
{
	::std::string_view const so_c{arena.intern_string(plugin_so_path)};
	void *h{dyn_open(so_c.data())};
	if (h == nullptr) [[unlikely]]
	{
		diag.code = errc::lto_error;
		diag.message = ::fast_io::concat_fast_io("fast_ld: failed to dlopen LTO plugin: ", plugin_so_path);
		return false;
	}
	auto const onload{reinterpret_cast<onload_fn_t>(dyn_sym(h, "onload"))};
	if (onload == nullptr) [[unlikely]]
	{
		diag.code = errc::lto_error;
		diag.message = ::fast_io::concat_fast_io("fast_ld: LTO plugin missing onload(): ", plugin_so_path);
		return false;
	}

	g_plugin.dl_handle = h;
	g_plugin.claim_hook = nullptr;
	g_plugin.all_syms_hook = nullptr;
	g_plugin.cleanup_hook = nullptr;
	g_plugin.arena = __builtin_addressof(arena);
	g_plugin.inputs = inputs;
	g_plugin.num_inputs = num_inputs;
	g_plugin.claimed_syms.clear();
	g_plugin.claimed_syms.resize(num_inputs);
	g_plugin.handle_to_claimed_ord.assign(num_inputs, static_cast<::std::size_t>(-1));
	g_plugin.added_files.clear();
	g_plugin.added_libs.clear();

	::fast_ld::core::fld_vec<ld_plugin_tv> tvs{};
	auto push_val = [&](int tag, int val) {
		ld_plugin_tv tv{};
		tv.tv_tag = tag;
		tv.tv_u.tv_val = val;
		tvs.push_back(tv);
	};
	auto push_str = [&](int tag, char const *s) {
		ld_plugin_tv tv{};
		tv.tv_tag = tag;
		tv.tv_u.tv_string = s;
		tvs.push_back(tv);
	};
	auto push_fn = [&](int tag, auto fn) {
		ld_plugin_tv tv{};
		tv.tv_tag = tag;
		tv.tv_u.tv_ptr = reinterpret_cast<void *>(fn);
		tvs.push_back(tv);
	};

	push_val(LDPT_API_VERSION, 1);
	push_val(LDPT_LINKER_OUTPUT, ldpo_output_kind);
	push_str(LDPT_OUTPUT_NAME, arena.intern_string(output_name).data());
	for (::std::size_t i{}; i != num_plugin_opts; ++i)
	{
		push_str(LDPT_OPTION, arena.intern_string(plugin_opts[i]).data());
	}
	push_fn(LDPT_REGISTER_CLAIM_FILE_HOOK, cb_register_claim_file);
	push_fn(LDPT_REGISTER_ALL_SYMBOLS_READ_HOOK, cb_register_all_symbols_read);
	push_fn(LDPT_REGISTER_CLEANUP_HOOK, cb_register_cleanup);
	push_fn(LDPT_ADD_SYMBOLS, cb_add_symbols);
	push_fn(LDPT_ADD_SYMBOLS_V2, cb_add_symbols);
	push_fn(LDPT_GET_SYMBOLS, cb_get_symbols);
	push_fn(LDPT_GET_SYMBOLS_V2, cb_get_symbols);
	push_fn(LDPT_GET_SYMBOLS_V3, cb_get_symbols);
	push_fn(LDPT_ADD_INPUT_FILE, cb_add_input_file);
	push_fn(LDPT_ADD_INPUT_LIBRARY, cb_add_input_library);
	push_fn(LDPT_GET_INPUT_FILE, cb_get_input_file);
	push_fn(LDPT_RELEASE_INPUT_FILE, cb_release_input_file);
	push_fn(LDPT_GET_VIEW, cb_get_view);
	push_fn(LDPT_MESSAGE, cb_message);
	push_val(LDPT_NULL, 0);

	if (onload(tvs.data()) != LDPS_OK || g_plugin.claim_hook == nullptr) [[unlikely]]
	{
		diag.code = errc::lto_error;
		diag.message = ::fast_io::concat_fast_io("fast_ld: LTO plugin onload() failed");
		return false;
	}

	out_claimed.assign(num_inputs, false);
	out_symbols.clear();
	out_symbols.resize(num_inputs);
	::std::size_t claimed_ord{};

	for (::std::size_t i{}; i != num_inputs; ++i)
	{
		ld_plugin_input_file f{};
		void *handle{reinterpret_cast<void *>(static_cast<::std::uintptr_t>(i + 1u))};
		(void)cb_get_input_file(handle, __builtin_addressof(f));
		int claimed{};
		int const rc{g_plugin.claim_hook(__builtin_addressof(f), __builtin_addressof(claimed))};
		(void)cb_release_input_file(handle);
		if (rc == LDPS_OK && claimed != 0)
		{
			out_claimed[i] = true;
			g_plugin.handle_to_claimed_ord[i] = claimed_ord++;
			out_symbols[i] = ::std::move(g_plugin.claimed_syms[i]);
		}
	}
	return true;
}

bool gnu_plugin_run_codegen(
	gnu_plugin_symbol_resolution const *const *per_file_resolutions,
	::std::size_t const *per_file_num_syms,
	::std::size_t num_claimed_files,
	::fast_ld::core::concurrent_bump_arena &arena,
	::fast_ld::core::fld_vec<generated_native_object> &out_objects,
	::fast_ld::core::fld_vec<::std::string_view> &out_extra_libs,
	link_diagnostic &diag) noexcept
{
	(void)num_claimed_files;
	out_objects.clear();
	out_extra_libs.clear();
	if (g_plugin.all_syms_hook == nullptr)
	{
		return true;
	}
	g_plugin.arena = __builtin_addressof(arena);
	g_plugin.resolutions = per_file_resolutions;
	g_plugin.resolution_counts = per_file_num_syms;

	if (g_plugin.all_syms_hook() != LDPS_OK) [[unlikely]]
	{
		diag.code = errc::lto_error;
		diag.message = ::fast_io::concat_fast_io("fast_ld: LTO plugin all_symbols_read_hook() failed");
		return false;
	}

	for (::std::string_view fpath : g_plugin.added_files)
	{
#if defined(__cpp_exceptions)
		try
#endif
		{
			::fast_io::native_file_loader fl{
				fpath,
				::fast_io::open_mode::in | ::fast_io::open_mode::follow};
			if (fl.size() != 0u)
			{
				::std::byte *copied{arena.allocate_bytes(fl.size(), 16u)};
				__builtin_memcpy(copied, fl.data(), fl.size());
				out_objects.push_back(generated_native_object{fpath, copied, fl.size()});
			}
		}
#if defined(__cpp_exceptions)
		catch (::fast_io::error)
		{
		}
#endif
	}

	out_extra_libs = g_plugin.added_libs;
	if (g_plugin.cleanup_hook != nullptr)
	{
		(void)g_plugin.cleanup_hook();
	}
	return true;
}

} // namespace fast_ld::lto
