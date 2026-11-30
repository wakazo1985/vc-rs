import ast, unittest
from pathlib import Path
from voicebank_bank import VoiceBank, CHARACTERS

class Engine:
    def __init__(self): self.resets=0; self.calls=[]
    def clear_history(self): self.resets+=1
    def process(self,audio,*args): self.calls.append(args); return [args[0]]

class Block(list):
    def copy(self): return Block(self)
    def fill(self, v): self[:] = [v] * len(self)

class Routing(unittest.TestCase):
    def test_routes_and_repeated_selection(self):
        bank=VoiceBank.__new__(VoiceBank)
        bank.active=0
        bank.engines={i:Engine() for i in range(1,5)}
        bank.arguments={i:dict(pitch=i,formant=0,index_rate=0,rms_mix=1,threshold=-60,f0_method=0) for i in range(1,5)}
        for slot in (0,1,1,2,3,4,0,4):
            self.assertEqual(bank.process(slot,Block([42])),[slot] if slot else [0])
        self.assertEqual([bank.engines[i].resets for i in range(1,5)],[1,1,1,2])
        self.assertEqual([len(bank.engines[i].calls) for i in range(1,5)],[2,1,1,2])
        with self.assertRaises(ValueError): bank.process(5,[42])
if __name__=="__main__": unittest.main()
