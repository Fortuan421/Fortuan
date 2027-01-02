#!/usr/bin/env python3
"""check_glow.py finds a glow in each way it can be drawn, and leaves shadows and cast light alone."""
import sys, pathlib
sys.path.insert(0, str(pathlib.Path(__file__).parent))
from check_glow import glows, CPP, JS

BAD = [(CPP, x) for x in ('p.setShader(SkGradientShader::MakeRadial(at, r, cs, nullptr, 2, m));', 'p.setMaskFilter(SkMaskFilter::MakeBlur(kNormal_SkBlurStyle, 4));',
       'void glowLine(SkCanvas* c, const SkPath& p) {', 'auto glow = [&](float y) {', '{"logic|Hairline", "glow|Glow"}', 'static constexpr float kGlow = 0.2f, kCast = 1;')]
BAD += [(JS, x) for x in ("ctx.shadowColor='#f33';", 'ctx.shadowColor=`rgba(255,60,60,.5)`;', 'g=ctx.createRadialGradient(0,0,0,0,0,9)', 'filter: blur(4px);')]
GOOD = [(CPP, x) for x in ('p.setShader(SkGradientShader::MakeLinear(at, cs, nullptr, 2, m));', 'static constexpr float kGlow = 0, kCast = 0.8f;', 'lit.edge(bounds(), 3, true);',
        'p.setMaskFilter(SkMaskFilter::MakeBlur(kNormal_SkBlurStyle, 4));  // no glow: a dark shadow', '// no glow: a planet\np.setShader(SkGradientShader::MakeRadial(at, r, cs, nullptr, 2, m));', '// MakeRadial( in a remark')]
GOOD += [(JS, x) for x in ('ctx.shadowColor=`rgba(0,0,0,${.55*light})`;', "ctx.shadowColor='#000';", "if(ctx.shadowColor==c)return;")]
wrong = [x for r, x in BAD if not list(glows(x, r))] + [x for r, x in GOOD if list(glows(x, r))]
for x in wrong:
    print("wrong answer:", x)
print(f"{len(BAD) + len(GOOD) - len(wrong)} of {len(BAD) + len(GOOD)} right")
sys.exit(1 if wrong else 0)
