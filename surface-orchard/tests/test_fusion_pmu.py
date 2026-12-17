"""Compare login observations with the exact C predicate shared by all three drivers."""
import itertools
from pathlib import Path
import subprocess
import sys
import tempfile
import unittest

ROOT = Path(__file__).resolve().parents[1]
sys.path.insert(0, str(ROOT/"tools"))
from fusion_state import pmu_report


ORACLE = r"""
#include "PmuReport.h"
#include <stdio.h>
int main(void) {
    unsigned init, both, word;
    while (scanf("%x%x%x",&init,&both,&word)==3) {
        if (putchar(orchard_pmu_report(word,init,both,both!=0) ? word>>28 : 0)==EOF) return 1;
    }
    return feof(stdin) ? 0 : 1;
}
"""


class PmuSummaryTests(unittest.TestCase):
    def test_board_finding_matches_shared_c_gate(self):
        limits = ((0x20001,0),(0x30004,0),(0x1000100,0),(0x30004,0x40006),
                  (0x20001,0x1000100),(0x10001,0),(0x30004,0x20004),(0x30004,0x30003),
                  (0x1010001,0),(0x30004,0x30000),(0x30004,0x400101))
        counts = (0,1,2,3,4,5,6,255,256,257,511)
        words = [(state<<28)|(i<<16)|d for state,i,d in itertools.product(range(16),counts,counts)]
        words.extend(0x40040006 ^ (1<<bit) for bit in range(32))
        data = "".join(f"{i:x} {b:x} {w:x}\n" for (i,b),w in itertools.product(limits,words))
        with tempfile.TemporaryDirectory() as tmp:
            exe = Path(tmp)/"pmu"
            subprocess.run(["cc","-std=c11","-Wall","-Wextra","-Werror","-I",ROOT/"gpu/gp106",
                            "-x","c","-","-o",exe],input=ORACLE,text=True,check=True,timeout=30)
            expected = subprocess.check_output([exe],input=data.encode("ascii"),timeout=15)
        self.assertEqual(len(expected),len(limits)*len(words))
        self.assertEqual(set(expected),{0,1,2,3,4})
        statuses = {"reset":1,"occupied":2,"insufficient":3,"fits":4}
        for ((init,both),word),code in zip(itertools.product(limits,words),expected):
            node = dict(OrchardBoardPreOS=bool(both),OrchardInitBlocks=init,OrchardPmuResult=word)
            if both:
                node["OrchardCombinedBlocks"]=both
            try:
                result = statuses[pmu_report(node)]
            except ValueError:
                result = 0
            self.assertEqual(result,code,node)
