#pragma once

namespace fast_io
{

struct linux_statxbuf
{
	::std::uint_least32_t stx_mask;
	::std::uint_least32_t stx_blksize;
	::std::uint_least64_t stx_attributes;
	::std::uint_least32_t stx_nlink;
	::std::uint_least32_t stx_uid;
	::std::uint_least32_t stx_gid;
	::std::uint_least16_t stx_mode;
	::std::uint_least16_t spare0[1];
	::std::uint_least64_t stx_ino;
	::std::uint_least64_t stx_size;
	::std::uint_least64_t stx_blocks;
	::std::uint_least64_t stx_attributes_mask;

	::fast_io::linux_statx_timestamp stx_atime;
	::fast_io::linux_statx_timestamp stx_btime;
	::fast_io::linux_statx_timestamp stx_ctime;
	::fast_io::linux_statx_timestamp stx_mtime;

	::std::uint_least32_t stx_rdev_major;
	::std::uint_least32_t stx_rdev_minor;
	::std::uint_least32_t stx_dev_major;
	::std::uint_least32_t stx_dev_minor;

	::std::uint_least64_t stx_mnt_id;

	::std::uint_least32_t stx_dio_mem_align;
	::std::uint_least32_t stx_dio_offset_align;

	::std::uint_least64_t stx_subvol;

	::std::uint_least32_t stx_atomic_write_unit_min;
	::std::uint_least32_t stx_atomic_write_unit_max;
	::std::uint_least32_t stx_atomic_write_segments_max;
	::std::uint_least32_t stx_dio_read_offset_align;
	::std::uint_least32_t stx_atomic_write_unit_max_opt;
	::std::uint_least32_t spare2[1];
	::std::uint_least64_t spare3[8];
};

static_assert(sizeof(linux_statxbuf) == 256u);

} // namespace fast_io
