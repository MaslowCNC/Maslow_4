# ESP3D WebUI Compilation Guide

This is a quick reference for compiling the ESP3D WebUI. For detailed development information, see [HOWTO-Test-Locally.md](HOWTO-Test-Locally.md).

## Quick Start

```bash
# 1. Install dependencies (one-time setup)
npm install

# 2. Build for English language (recommended)
gulp package --lang en

# 3. Output: dist/index.html.gz (~153 KiB)
```

## System Requirements

- **Node.js**: v20+ 
- **npm**: v10+
- **Python**: v3.12+ (for testing only)

## Build Commands

### Single Language (Recommended for ESP32)
```bash
gulp package --lang en      # English (~153 KiB)
# Other single-language builds are subject to the same size check.
# ... other languages available
```

### Multiple Languages (May be too large for ESP32)
```bash
gulp package                 # All languages (may exceed the ESP32 size budget)
```

### NPM Shortcuts
```bash
npm run build:en            # Build English only
npm run build               # Build all languages  
npm run start               # Build English + start test server
```

## Testing Your Build

⚠️ **Always test on actual hardware for reliable results.**

```bash
# Upload dist/index.html.gz to your ESP32 device
# Access via the ESP32's IP address
```

The local proxy server (fluidnc-web-sim.py) can introduce bugs and doesn't accurately represent how the UI behaves on actual hardware. For reliable testing, always upload to your ESP32 device.

## Automated Compilation

🤖 **Don't want to compile locally?** Use GitHub Actions:

### Option 1: Request @MaslowBot as Reviewer
1. Create a Pull Request
2. Add @MaslowBot as a reviewer  
3. Download "Updated UI.zip" from Actions tab

### Option 2: Comment Trigger
1. Comment "please build" or "/build" on any PR
2. Get downloadable build artifact with instructions

## Build Output

- **Compressed**: `dist/index.html.gz` (~153 KiB for English) ← Upload this to ESP32
- **Uncompressed**: `dist/index.html` (~650 KiB) ← For development only

## File Size Limits

The smallest supported filesystem partition is 192 KiB (`firmware/min_littlefs.csv`).
The UI build enforces a 160 KiB compressed-file budget, leaving the remaining space for
machine configurations and filesystem overhead. Builds over this limit fail with the measured
size and maximum.

## Troubleshooting

### Dependencies Missing
```bash
# Node.js/npm missing? Install from nodejs.org
node --version    # Check version
npm --version     # Check version

# Python dependencies missing?
pip3 install flask zeroconf websockets requests
```

### Build Warnings
JSHint ES6/ES8 warnings are **normal** and don't break the build.

### Build Too Large
Build a single language: `gulp package --lang en`

## Language Availability

Full list of supported languages:
- `en` - English
- `fr` - French  
- `es` - Spanish
- `de` - German
- `it` - Italian
- `ja` - Japanese
- `pl` - Polish
- `ptbr` - Portuguese (Brazil)
- `ru` - Russian
- `tr` - Turkish  
- `uk` - Ukrainian
- `zh_CN` - Chinese (Simplified)
- `hu` - Hungarian

## Next Steps

- **Development**: See [HOWTO-Test-Locally.md](HOWTO-Test-Locally.md)
- **Installation**: Upload `dist/index.html.gz` to your ESP32
- **Issues**: Create an issue or discussion on GitHub
- **Automated builds**: Use @MaslowBot reviewer for hands-off compilation