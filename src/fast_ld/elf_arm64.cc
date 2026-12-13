#include <fast_ld/elf/elf_linker.h>

namespace fast_ld::elf::linker_impl
{

bool run_elf_target_arm64(
	elf_link_config &cfg,
	::fast_ld::core::concurrent_bump_arena &arena,
	::fast_ld::core::fld_vec<::fast_ld::core::mapped_input_file> &owned_files,
	parsed_linker_script &merged_script,
	::fast_ld::core::fld_vec<raw_loaded_item> &loaded_items,
	link_diagnostic &diag)
{
	return link_elf_for_target_impl<elf_machine_target::arm64>(
		cfg, arena, owned_files, merged_script, loaded_items, diag);
}

bool run_elf_target_arm64be(
	elf_link_config &cfg,
	::fast_ld::core::concurrent_bump_arena &arena,
	::fast_ld::core::fld_vec<::fast_ld::core::mapped_input_file> &owned_files,
	parsed_linker_script &merged_script,
	::fast_ld::core::fld_vec<raw_loaded_item> &loaded_items,
	link_diagnostic &diag)
{
	return link_elf_for_target_impl<elf_machine_target::arm64be>(
		cfg, arena, owned_files, merged_script, loaded_items, diag);
}

} // namespace fast_ld::elf::linker_impl
