import sys
import unittest
from pathlib import Path
sys.path.insert(0,str(Path(__file__).resolve().parents[1]/"src"))
from voice_session import Voice, Selection

class Audio:
    def __init__(self,value): self.value=value
    def __mul__(self,other): return Audio(self.value*other)
class Engine:
    def __init__(self,slot): self.slot=slot; self.resets=0; self.calls=[]
    def reset_stream_history(self): self.resets+=1
    def process(self,samples,*args): self.calls.append(args); return self.slot
class SelectionTest(unittest.TestCase):
    def test_selection(self):
        engines={i:Engine(i) for i in range(1,5)}
        voices={i:Voice(i,(i,0,0,1,-60,0),engines[i]) for i in engines}
        sel=Selection(voices)
        self.assertEqual(sel.render(0,Audio(42)).value,0)
        for i in range(1,5):
            self.assertEqual(sel.render(i,Audio(42)),i)
            self.assertEqual(sel.render(i,Audio(42)),i)
            self.assertEqual(engines[i].resets,1)
            self.assertEqual(engines[i].calls,[(i,0,0,1,-60,0)]*2)
        sel.render(0,Audio(42))
        sel.render(1,Audio(42))
        self.assertEqual(engines[1].resets,2)
        with self.assertRaises(ValueError): sel.render(5,Audio(0))
        sel.render(1,Audio(42),41)
        self.assertEqual(engines[1].resets,3)
        sel.render(1,Audio(42),41)
        self.assertEqual(engines[1].resets,3)
        sel.render(1,Audio(42),57)
        self.assertEqual(engines[1].resets,4)
if __name__=="__main__": unittest.main()
