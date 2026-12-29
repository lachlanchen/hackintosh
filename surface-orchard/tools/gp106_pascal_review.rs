// SPDX-License-Identifier: MIT
// Appended to data-only, pinned Rust readers by compare_gp106_pascal.py.
// Nothing in this translation unit links to the controller or a kernel.
use pascal::DevinitImage;
use std::io::{self, Read};

#[derive(Default, Debug, Eq, PartialEq)]
struct Delta {
    different: usize,
    extra: usize,
    extra_nonzero: usize,
}

fn compare(actual: &[u8], expected: &[u8]) -> Option<Delta> {
    let shared = actual.get(..expected.len())?;
    let rest = &actual[shared.len()..];
    Some(Delta {
        different: shared.iter().zip(expected).filter(|(a,b)| a != b).count(),
        extra: rest.len(),
        extra_nonzero: rest.iter().filter(|b| **b != 0).count(),
    })
}

// The init-table and bootscript lengths come from BIT I, independently
// of the destinations used to calculate the contiguous staging length.
fn regions(primary: &[u8]) -> Option<[(usize,usize); 2]> {
    let mut found = primary.windows(6).enumerate().filter(|(_,b)| *b == b"\xff\xb8BIT\0");
    let bit = &primary[found.next()?.0..];
    if found.next().is_some() { return None; }
    let head = *bit.get(8)? as usize;
    let stride = *bit.get(9)? as usize;
    let count = *bit.get(10)? as usize;
    if head < 12 || stride < 6 { return None; }
    let mut tokens = bit.get(head..head+stride*count)?.chunks_exact(stride).filter(|t| t[0]==b'I');
    let init = tokens.next()?;
    if tokens.next().is_some() || init[1]!=1 || le::get::u16(init,2)?<28 { return None; }
    let base = le::get::u16(init,4)? as usize;
    let section = |i| {
        let offset = le::get::u16(primary,base+i)? as usize;
        let size = le::get::u16(primary,base+i+2)? as usize;
        primary.get(offset..offset+size.div_ceil(4)*4)?;
        (size>0).then_some((offset,size))
    };
    Some([section(20)?,section(24)?])
}

#[derive(Debug, Eq, PartialEq)]
struct Program {
    blocks: usize,
    code_padding: usize,
    data_words: usize,
    packed_bytes: usize,
}

struct Packed {
    program: Program,
    data: Vec<u8>,
}

fn pack(rom: &[u8], image: &DevinitImage) -> Option<Packed> {
    let mut code = vec![0xa5; pascal::MAX_DEVINIT_DMA_BYTES];
    let mut data = vec![0xa5; pascal::MAX_DEVINIT_DMA_BYTES];
    let size = pascal::pack_devinit_buffers(rom,image,&mut code,&mut data).ok()?;
    let bytes = image.imem_load_size as usize;
    let code_end = size.code_buf_size as usize;
    let initial = image.dmem_load_size as usize;
    let source = image.ucode_rom_offset;
    let origin = source.checked_add(image.dmem_offset as usize)?;
    data.truncate(size.data_buf_size as usize);
    if image.imem_phys_base != 0 || image.dmem_phys_base != 0 || initial%4 != 0 ||
        bytes == 0 || code_end != bytes.div_ceil(256)*256 ||
        size.non_sec_code_off != 0 || size.non_sec_code_size != size.sec_code_off ||
        size.sec_code_off.checked_add(size.sec_code_size)? as usize != code_end ||
        code.get(..bytes)? != rom.get(source..source+bytes)? ||
        code.get(bytes..code_end)?.iter().any(|b| *b!=0) ||
        data.get(..initial)? != rom.get(origin..origin+initial)? { return None; }
    Some(Packed {
        program: Program { blocks: code_end/256, code_padding: code_end-bytes,
                           data_words: initial/4, packed_bytes: data.len() },
        data,
    })
}

#[derive(Debug, Eq, PartialEq)]
struct Review {
    devinit: Program,
    preos: Program,
    table: Delta,
    script: Delta,
}

fn inspect(rom: &[u8]) -> Option<(Review, DevinitImage, DevinitImage)> {
    let legacy = rom_validate::walk_expansion_rom(rom,false);
    let extended = rom_validate::walk_expansion_rom(rom,true);
    // This is the nested Surface layout, not an alternative admission rule.
    if legacy.declared_extent.is_some() || extended.declared_extent? > 0x80000 ||
        !matches!(p100::parse(rom), Err(p100::Error::UnsupportedImages)) { return None; }
    let init = pascal::parse_devinit_from_rom(rom).ok()?;
    if init != pascal::parse_devinit_from_acpi_rom(rom).ok()? { return None; }
    let pre = pascal::parse_preos_from_rom(rom).ok()??;
    let a = pack(rom,&init)?;
    let b = pack(rom,&pre)?;
    let primary = rom.get(..legacy.img0_len)?;
    let [(table,nt),(script,ns)] = regions(primary)?;
    let t = init.tables_dmem_off as usize;
    let s = init.scripts_dmem_off as usize;
    let nt4 = nt.div_ceil(4)*4;
    let ns4 = ns.div_ceil(4)*4;
    if nt%4 != 2 || ns%4 != 1 || table!=init.tables_rom_off || script!=init.scripts_rom_off ||
        t!=a.program.data_words*4 || s<t+nt4 || s-t!=init.tables_size as usize ||
        ns!=init.scripts_size as usize || s+ns4>a.data.len() ||
        a.data.get(t..s)?!=primary.get(table..table+(s-t))? ||
        a.data.get(s..s+ns)?!=primary.get(script..script+ns)? ||
        a.data[s+ns..].iter().any(|v| *v!=0) ||
        b.data[b.program.data_words*4..].iter().any(|v| *v!=0) { return None; }
    let result = Review {
        table: compare(&a.data[t..s],primary.get(table..table+nt4)?)?,
        script: compare(&a.data[s..],primary.get(script..script+ns4)?)?,
        devinit: a.program, preos: b.program,
    };
    Some((result,init,pre))
}

fn review(rom: &[u8]) -> Option<Review> {
    if rom.len()!=0x90000 || rom[..0x10000]!=rom[0x80000..] ||
        rom[..0x40000]==rom[0x40000..0x80000] { return None; }
    let short = inspect(&rom[..0x80000])?;
    (short==inspect(rom)?).then_some(short.0)
}

fn main() -> std::process::ExitCode {
    let mut bytes=Vec::new();
    if io::stdin().take(0x90001).read_to_end(&mut bytes).is_ok() {
        if let Some(counts)=review(&bytes) {
            if counts.table.different==0 && counts.script.extra_nonzero==0 {
                let i=counts.devinit;
                let p=counts.preos;
                println!("{:?}", [i.blocks,i.code_padding,i.data_words,i.packed_bytes,
                    p.blocks,p.code_padding,p.data_words,p.packed_bytes,
                    counts.table.extra,counts.table.extra_nonzero,
                    counts.script.different,counts.script.extra]);
            }
        }
    }
    bytes.fill(0);
    // Even an exact agreement is not authorization to start a controller.
    std::process::ExitCode::from(77)
}
