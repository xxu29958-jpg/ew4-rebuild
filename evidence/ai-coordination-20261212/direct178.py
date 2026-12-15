"""Check the same touched decisions using the shipping rule object without the diagnostic."""
from paths178 import *
cases=changed|{h for h in used if arm[h].brief[18]!=active[h].brief[18]}
# Include a spread of unchanged and tree visits for both adapters.
for sample in [used-diff, scope-used, diff-changed, controls]:
    cases.update(sorted(sample)[:8])
plain=trial(out/'direct',cases)
assert all(same(z,arm[h]) and z.summary==arm[h].summary for h,z in plain.items())
print("shipping paths",len(cases))
