// SPDX-License-Identifier: MIT
// The harness appends two pinned sections from vbios_devinit.rs at build time.
#[allow(dead_code)]
mod le;

// macOS Intel also has Rust 1.77, before Option::is_none_or was stabilized.
#[allow(dead_code)]
trait NoneOr<T> {
    fn is_none_or(self, f: impl FnOnce(T) -> bool) -> bool;
}
impl<T> NoneOr<T> for Option<T> {
    fn is_none_or(self, f: impl FnOnce(T) -> bool) -> bool {
        self.map_or(true, f)
    }
}

#[repr(C)]
pub struct Output {
    pub code: [u8; MAX_DEVINIT_DMA_BYTES],
    pub data: [u8; MAX_DEVINIT_DMA_BYTES],
    pub code_size: u32,
    pub data_size: u32,
    pub table_span: u32,
    pub script_span: u32,
    pub code_source: u32,
    pub data_source: u32,
    pub table_source: u32,
    pub script_source: u32,
}

/// # Safety
/// The C++ fixture passes a live immutable vector of length n and a separate
/// writable Output. No borrowed buffer survives this call.
#[no_mangle]
pub unsafe extern "C" fn nvdriver_pack(ptr: *const u8, n: usize, out: *mut Output) -> u32 {
    if ptr.is_null() || out.is_null() || n == 0 || n > 0x90000 {
        return 0;
    }
    let rom = unsafe { core::slice::from_raw_parts(ptr, n) };
    let Ok(img) = parse_devinit_from_rom(rom) else { return 0 };
    let out = unsafe { &mut *out };
    let Ok(packed) = pack_devinit_buffers(rom, &img, &mut out.code, &mut out.data) else {
        return 0;
    };
    out.code_size = packed.code_buf_size;
    out.data_size = packed.data_buf_size;
    out.table_span = img.tables_size;
    out.script_span = img.scripts_size;
    out.code_source = img.ucode_rom_offset as u32;
    out.data_source = out.code_source + img.dmem_offset;
    out.table_source = img.tables_rom_off as u32;
    out.script_source = img.scripts_rom_off as u32;
    1
}
