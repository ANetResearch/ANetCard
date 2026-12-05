"""Sphinx configuration for the ANet Card Firmware documentation."""

project = "ANet Card Firmware"
author = "ANet Research"
copyright = "2026, ANet Research"
release = "0.2.0"

extensions = []
templates_path = []
exclude_patterns = ["_build"]
language = "zh_CN"

html_theme = "sphinx_rtd_theme"
html_title = "ANet Card Firmware"
html_static_path = ["_static"]
html_theme_options = {
    "navigation_depth": 3,
    "collapse_navigation": False,
}
