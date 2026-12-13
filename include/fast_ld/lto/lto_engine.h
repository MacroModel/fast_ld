#pragma once

#include <cstddef>
#include <cstdint>
#include <string_view>

#include <fast_io.h>

#include "../core/arena_pool.h"
#include "../core/input_engine.h"
#include "../version.h"

namespace fast_ld::lto
{

enum class pic_mode : ::std::uint_least8_t
{
	static_non_pic = 0,
	pic_pie_or_shared = 1,
	dynamic_no_pic = 2,
	target_default = 3
};

enum class sym_def_kind : ::std::uint_least8_t
{
	regular_def = 0,
	weak_def = 1,
	tentative_common = 2,
	undefined = 3,
	weak_undefined = 4
};

enum class sym_visibility : ::std::uint_least8_t
{
	default_vis = 0,
	hidden_vis = 1,
	protected_vis = 2,
	internal_vis = 3
};

struct bitcode_symbol
{
	::std::string_view name{};
	sym_def_kind def_kind{sym_def_kind::undefined};
	sym_visibility visibility{sym_visibility::default_vis};
	bool is_code{};
	bool is_comdat{};
};

struct bitcode_module_info
{
	::std::string_view identifier{};
	::std::string_view target_triple{};
	::std::byte const *bitcode_data{};
	::std::size_t bitcode_size{};
	bool is_thinlto{};
	::fast_ld::core::fld_vec<bitcode_symbol> symbols{};
	::fast_ld::core::fld_vec<::std::string_view> dependent_libs{};
};

struct lto_options
{
	::std::string_view explicit_liblto_path{};
	::std::string_view plugin_path{};
	::fast_ld::core::fld_vec<::std::string_view> plugin_opts{};
	::fast_ld::core::fld_vec<::std::string_view> mllvm_opts{};
	::std::string_view thinlto_cache_dir{};
	::std::uint32_t thinlto_cache_max_mb{};
	::std::uint32_t thinlto_jobs{};
	::std::string_view cpu{};
	::std::string_view save_temps_dir{};
	::std::string_view thinlto_prefix_old{};
	::std::string_view thinlto_prefix_new{};
	::std::string_view thinlto_obj_suffix_old{};
	::std::string_view thinlto_obj_suffix_new{};
	::std::string_view thinlto_index_only_rsp{};
	bool thinlto_index_only{};
	bool emit_debug_info{true};
	pic_mode pic{pic_mode::pic_pie_or_shared};
};

struct generated_native_object
{
	::std::string_view identifier{};
	::std::byte const *data{};
	::std::size_t size{};
};

/// @brief Returns true if `[data, data + size)` is raw or Darwin-wrapped LLVM bitcode (`BC\xC0\xDE` or `0x0B17C0DE`).
[[nodiscard]] bool is_llvm_bitcode_buffer(::std::byte const *data, ::std::size_t size) noexcept;

/// @brief Checks whether `libLTO` can be dynamically loaded on this host.
[[nodiscard]] bool is_native_liblto_available(::std::string_view explicit_path = {}) noexcept;

/// @brief Extracts symbols, target triple, and ThinLTO capability from an LLVM bitcode buffer in a thread-safe local context!
[[nodiscard]] bool inspect_bitcode_module(
	::std::byte const *data,
	::std::size_t size,
	::std::string_view identifier,
	::fast_ld::core::concurrent_bump_arena &arena,
	bitcode_module_info &out_info,
	link_diagnostic &diag,
	::std::string_view explicit_liblto_path = {}) noexcept;

/// @brief Inspects multiple bitcode buffers in parallel across `linker_thread_pool`.
[[nodiscard]] bool inspect_bitcode_modules_parallel(
	::fast_ld::core::linker_thread_pool &pool,
	bitcode_module_info *modules,
	::std::size_t num_modules,
	::fast_ld::core::concurrent_bump_arena &arena,
	link_diagnostic &diag,
	::std::string_view explicit_liblto_path = {}) noexcept;

/// @brief Compiles selected bitcode modules (ThinLTO via `thinlto_create_codegen` + persistent cache + index-only,
///        Full LTO via `lto_codegen_create_in_local_context`, or mixed ThinLTO + Full LTO) into in-memory native
///        object files (ELF / Wasm / COFF / Mach-O according to each module's target triple!).
[[nodiscard]] bool compile_lto_modules(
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
	link_diagnostic &diag) noexcept;

/// @brief GNU `ld` `plugin-api.h` (`liblto_plugin.so` / `LLVMgold.so`) fallback driver for GCC GIMPLE `-flto` objects!
struct gnu_plugin_input
{
	::std::string_view path{};
	::std::byte const *data{};
	::std::size_t size{};
	bool is_archive_member{};
	::std::uint64_t archive_offset{};
};

struct gnu_plugin_symbol_resolution
{
	::std::string_view name{};
	::std::int32_t ldpr_resolution{}; // LDPR_PREVAILING_DEF / LDPR_PREVAILING_DEF_IRONLY / LDPR_RESOLVED_EXEC / ...
};

/// @brief Probes and claims GCC GIMPLE LTO / plugin-managed objects via `-plugin <liblto_plugin.so>`,
///        returning claimed symbol tables per input file.
[[nodiscard]] bool gnu_plugin_claim_files(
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
	link_diagnostic &diag) noexcept;

/// @brief Finishes GNU `ld` plugin `all_symbols_read` codegen and loads all emitted native ELF objects into `arena`!
[[nodiscard]] bool gnu_plugin_run_codegen(
	gnu_plugin_symbol_resolution const *const *per_file_resolutions,
	::std::size_t const *per_file_num_syms,
	::std::size_t num_claimed_files,
	::fast_ld::core::concurrent_bump_arena &arena,
	::fast_ld::core::fld_vec<generated_native_object> &out_objects,
	::fast_ld::core::fld_vec<::std::string_view> &out_extra_libs,
	link_diagnostic &diag) noexcept;

} // namespace fast_ld::lto
