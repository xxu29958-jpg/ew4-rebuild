"""Generate the 236 invoice on the 243 observer with an extra pass trace."""
from pathlib import Path
import sys

here = Path(__file__).resolve().parent
text = (here/"meters236.py").read_text("utf8")
text = text.replace("bb23d2be73d877bed90d60451f3ce4cfc2da9fc5fe1336fe20a46b455c784a80",
                    "0d57b07efd2720de4ab94c36d0c1811f7060f2d5564b406cacd1c2a4bd287998")
text = text.replace('    if (label.starts_with("replacement_")) {',
                    r'''    if (label=="replacement_pass" || label=="replacement_attempt")
        std::cerr<<"O\t"<<measured_step<<'\t'<<seat<<'\t'<<label<<'\t'<<value<<'\n';
    if (label.starts_with("replacement_")) {''')
exec(compile(text, "meters236.py", "exec"))
