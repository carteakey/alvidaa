"""Portable catalog boundary tests; no GPU, vendor libraries or TV access."""
import json
from pathlib import Path
import subprocess
import tempfile
import unittest

ROOT=Path(__file__).resolve().parents[1]

def catalog():
    roles='wallpaper deck_blur grid_frost grid_deck_blur glass_tint shelf_shadow focus_shadow topbar top_focus title'.split()
    lines=['revision 18446744073709551615','texture atlas.rgba 32 32']
    lines += ['bind '+name+' 0' for name in roles]
    lines += [f'sprite favorite {i} 0 0 0 1 1' for i in range(6)]
    lines += [f'sprite app {i} 0 0 0 1 1' for i in range(11)]
    lines += [f'glyph {i} 0 0 0 1 1 24 32 15' for i in range(11)]
    return '\n'.join(lines)+'\n'

class CatalogTests(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        cls.temp=tempfile.TemporaryDirectory();cls.addClassCleanup(cls.temp.cleanup)
        path=Path(cls.temp.name);source=path/'driver.c';cls.driver=path/'driver'
        source.write_text(r'''
#include "catalog.h"
#include <stdio.h>
#include <string.h>
int main(void){char data[65537],error[256];size_t n=fread(data,1,sizeof(data),stdin);ag_home_catalog out,before;memset(&out,0x7a,sizeof(out));before=out;
int ok=ag_home_catalog_parse(data,n,&out,error,sizeof(error));printf("{\"ok\":%d,\"unchanged\":%d,\"textures\":%zu,\"bytes\":%zu}",ok,ok?0:!memcmp(&out,&before,sizeof(out)),ok?out.texture_count:0,ok?out.texture_bytes:0);return 0;}
''')
        subprocess.run(['cc','-std=c11','-Wall','-Wextra','-Werror','-I'+str(ROOT/'native/home'),str(source),str(ROOT/'native/home/catalog.c'),'-o',str(cls.driver)],check=True,capture_output=True,text=True)
    def parse(self,text):
        if isinstance(text,str):text=text.encode()
        r=subprocess.run([str(self.driver)],input=text,capture_output=True,check=True,timeout=3)
        return json.loads(r.stdout)
    def refused(self,text):
        result=self.parse(text);self.assertEqual(result['ok'],0);self.assertEqual(result['unchanged'],1)
    def test_complete_high_revision_and_final_line_without_newline(self):
        for text in [catalog(),catalog().rstrip(), '# comment\n'+catalog()]:
            with self.subTest(text=text[:40]):self.assertEqual(self.parse(text),{'ok':1,'unchanged':0,'textures':1,'bytes':4096})
    def test_missing_duplicate_unknown_and_reordered_bindings(self):
        good=catalog()
        for bad in [good.replace('bind title 0\n',''),good+'bind title 0\n',good+'bind evil 0\n',good.replace('glyph 10 0 0 0 1 1 24 32 15\n',''),good+'sprite app 10 0 0 0 1 1\n',good+'texture late.rgba 2 2\n',good.replace('revision 18446744073709551615','revision 0'),good+'revision 1\n']:
            with self.subTest(bad=bad[-60:]):self.refused(bad)
    def test_paths_and_memory_budgets(self):
        for name in ['../secret.rgba','/tmp/a.rgba','a/asset.rgba','a\\asset.rgba','..','a..b']:
            self.refused(catalog().replace('atlas.rgba',name))
        for dimensions in ['4096 4096','0 32','4294967296 32','999999999999999999999999999 1']:
            self.refused(catalog().replace('32 32',dimensions,1))
        self.refused(catalog().replace('bind wallpaper 0','texture atlas.rgba 32 32\nbind wallpaper 0'))
    def test_numeric_overflow_nonfinite_uv_and_glyph_restrictions(self):
        for replacement in ['sprite app 0 9 0 0 1 1','sprite app 0 0 .9 0 .2 1','sprite app 0 0 nan 0 1 1','sprite app 0 0 0 0 0 1','sprite app 0 0 0 -1 1 1','sprite app 0 0 inf 0 1 1']:
            self.refused(catalog().replace('sprite app 0 0 0 0 1 1',replacement))
        for metrics in ['0 32 15','24 999 15','24 32 nan','24 32 -1']:
            self.refused(catalog().replace('24 32 15',metrics,1))
        self.refused(catalog().replace('18446744073709551615','18446744073709551616'))
    def test_input_and_line_limits_are_transactional(self):
        for text in [b'',b'\0'+catalog().encode(),b'\xff'+catalog().encode(),b'#'+b'a'*512+b'\n'+catalog().encode(),b'#\n'*513+catalog().encode(),b'#'+b'a'*65536]:
            self.refused(text)
    def test_explicit_pixel_formats_account_exact_channel_bytes(self):
        rgb=catalog().replace('texture atlas.rgba 32 32','texture atlas.rgba 32 32 rgb8')
        self.assertEqual(self.parse(rgb),{'ok':1,'unchanged':0,'textures':1,'bytes':3072})
        rgba=catalog().replace('texture atlas.rgba 32 32','texture atlas.rgba 32 32 rgba8')
        self.assertEqual(self.parse(rgba),{'ok':1,'unchanged':0,'textures':1,'bytes':4096})
        for value in ['rgb','RGB8','rgb565','rgb8 extra']:
            self.refused(catalog().replace('texture atlas.rgba 32 32','texture atlas.rgba 32 32 '+value))
    def test_role_subrectangles_preserve_uv_bounds_and_reject_malformed_forms(self):
        good=catalog().replace('bind grid_frost 0','bind grid_frost 0 .1 .2 .3 .4')
        self.assertEqual(self.parse(good)['ok'],1)
        for value in ['0 0 1','0 0 1 1 extra','nan 0 1 1','.9 0 .2 1','0 -1 1 1','0 0 0 1']:
            self.refused(catalog().replace('bind grid_frost 0','bind grid_frost 0 '+value))

if __name__=='__main__':unittest.main()
