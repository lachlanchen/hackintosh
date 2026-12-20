// SPDX-License-Identifier: MIT
// The harness appends pinned range types and the readback logic from
// nvdriver. The only backend is this in-memory pair of observations.
#![allow(dead_code)]

type NvStatus = u32;
pub trait Registers {
    fn read32(&mut self, offset: u32) -> Result<u32, NvStatus>;
    fn write32(&mut self, offset: u32, value: u32) -> Result<(), NvStatus>;
}

struct Sample {
    low: u32,
    high: u32,
    vpr: u32,
    wpr: u32,
}

impl Registers for Sample {
    fn read32(&mut self, offset: u32) -> Result<u32, NvStatus> {
        match offset {
            LOCAL_MEMORY_RANGE => Ok(0x6a),
            0x12006c => Ok(6),
            0x100cd0 => Ok(self.vpr),
            0x100cd4 => match self.wpr {
                2 => Ok(self.low),
                3 => Ok(self.high),
                4 => Ok(0x14),
                5 => Ok(5),
                7 => Ok(7),
                _ => Err(1),
            },
            _ => Err(1),
        }
    }

    fn write32(&mut self, offset: u32, value: u32) -> Result<(), NvStatus> {
        match offset {
            0x100cd0 => self.vpr = value,
            0x100cd4 => self.wpr = value,
            _ => return Err(1),
        }
        Ok(())
    }
}

#[no_mangle]
pub extern "C" fn nvdriver_region(low: u32, high: u32, start: u64, end: u64) -> bool {
    let mut sample = Sample { low, high, vpr: 1, wpr: 7 };
    let mut probe = Probe::new();
    let facts = probe.discover(&mut sample).unwrap();
    assert!(!probe.recovery_required() && sample.wpr == 7 && sample.vpr == 1);
    assert!(facts.wpr[1].is_none());
    facts.wpr[0] == Some(Range { start, end })
}
