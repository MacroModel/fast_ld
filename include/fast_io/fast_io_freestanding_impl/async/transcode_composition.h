#pragma once

namespace fast_io::async::details
{
/** @brief A custom layered read/write may replace an engine or change its input language. Standard layer visits,
 * including selected checkpoints, keep their cursors and scheduling when the recipe certifies each bounded step.
 */
template <bool Input,typename Path,::std::size_t Depth,typename Ref>
consteval bool transfer_standard_layers() noexcept
{
	using position = ::std::integral_constant<::std::size_t,Depth>;
	if constexpr (Input && requires(Ref &r,::std::byte *p,::std::size_t n,file_activity &a) {
		async_layer_read_define(io_type<Path>,position{},r,p,n,a);
	}) return false;
	else if constexpr (!Input && (requires(Ref &r,::std::byte const *p,::std::size_t n,file_activity &a) {
		async_layer_write_define(io_type<Path>,position{},::std::integral_constant<layer_action,layer_action::write>{},r,p,n,a);
	} || requires(Ref &r,::std::byte const *p,::std::size_t n,file_activity &a) {
		async_layer_write_define(io_type<Path>,position{},::std::integral_constant<layer_action,layer_action::publish>{},r,p,n,a);
	} || requires(Ref &r,::std::byte const *p,::std::size_t n,file_activity &a) {
		async_layer_write_define(io_type<Path>,position{},::std::integral_constant<layer_action,layer_action::finish>{},r,p,n,a);
	})) return false;
	else if constexpr (requires { typename Path::child_selection; async_stage_child_define(io_type<Ref>); })
	{
		using Child = typename decltype(async_stage_child_define(io_type<Ref>))::type;
		if constexpr (Input)
			return transfer_standard_layers<true,typename Path::child_selection,Depth+Path::local_count,input_ref_type<Child>>();
		else return transfer_standard_layers<false,typename Path::child_selection,Depth+Path::local_count,output_ref_type<Child>>();
	}
	else return true;
}

template <bool Input,typename Device,typename Ref>
consteval bool transfer_composable_layers() noexcept
{
	if constexpr (uses_selected_io_layers<Input,Device,Ref>)
		return transfer_standard_layers<Input,typename Device::layer_path,0,Ref>();
	else if constexpr (marked_device<Device>)
		return Input ? !awaitable_input<Ref> : !awaitable_output<Ref>;
	else return true;
}
}
