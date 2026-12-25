"""One colour and marker per filter strategy, shared by every chart (stdlib only).

The five hues pass a colour-blind separation check in this order; the marker repeats the identity
because the lines cross. Brute force is the grey reference.
"""
STYLE = {  # strategy: (colour, marker)
    "brute": ("#666666", "x"),
    "pre": ("#257de0", "o"),
    "post": ("#f47230", "s"),
    "strict": ("#00b894", "^"),
    "permissive": ("#6a4ce2", "D"),
    "auto": ("#ec4647", "*"),
}
REGIME_TITLE = {"indep": "independent", "corr": "correlated", "anti": "anti-correlated"}


def line(strategy, ms=4):
    """matplotlib plot() keywords for a strategy; auto is drawn on top."""
    color, marker = STYLE[strategy]
    return dict(color=color, marker=marker, ms=ms * (2 if marker == "*" else 1), lw=1.8,
                ls="--" if strategy == "brute" else "-", label=strategy, zorder=4 if strategy == "auto" else 3)
