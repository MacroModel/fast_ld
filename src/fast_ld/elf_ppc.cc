#include <fast_ld/elf/elf_linker.h>

namespace fast_ld::elf::linker_impl
{

bool run_elf_target_ppc64v2(
	elf_link_config &cfg,
	::fast_ld::core::concurrent_bump_arena &arena,
	::fast_ld::core::fld_vec<::fast_ld::core::mapped_input_file> &owned_files,
	parsed_linker_script &merged_script,
	::fast_ld::core::fld_vec<raw_loaded_item> &loaded_items,
	link_diagnostic &diag)
{
	return link_elf_for_target_impl<elf_machine_target::ppc64v2>(
		cfg, arena, owned_files, merged_script, loaded_items, diag);
}

bool run_elf_target_ppc64v1(
	elf_link_config &cfg,
	::fast_ld::core::concurrent_bump_arena &arena,
	::fast_ld::core::fld_vec<::fast_ld::core::mapped_input_file> &owned_files,
	parsed_linker_script &merged_script,
	::fast_ld::core::fld_vec<raw_loaded_item> &loaded_items,
	link_diagnostic &diag)
{
	return link_elf_for_target_impl<elf_machine_target::ppc64v1>(
		cfg, arena, owned_files, merged_script, loaded_items, diag);
}

bool run_elf_target_ppc32(
	elf_link_config &cfg,
	::fast_ld::core::concurrent_bump_arena &arena,
	::fast_ld::core::fld_vec<::fast_ld::core::mapped_input_file> &owned_files,
	parsed_linker_script &merged_script,
	::fast_ld::core::fld_vec<raw_loaded_item> &loaded_items,
	link_diagnostic &diag)
{
	return link_elf_for_target_impl<elf_machine_target::ppc32>(
		cfg, arena, owned_files, merged_script, loaded_items, diag);
}

} // namespace fast_ld::elf::linker_impl
