#!/usr/bin/env bash
set -e

BUNDLE_DIR="$(cd "$(dirname "$0")" && pwd)"
DATA_DIR="$(python3 -c 'import jupyter_core.paths as p; print(p.jupyter_data_dir())')"

# 1. Installeer Jupyter kernel + M binary
KERNEL_DIR="$DATA_DIR/kernels/m"
mkdir -p "$KERNEL_DIR"
cp "$BUNDLE_DIR/kernel/m_kernel.py" "$KERNEL_DIR/"

if [ -f "$BUNDLE_DIR/M" ]; then
  cp "$BUNDLE_DIR/M" "$KERNEL_DIR/M"
  chmod +x "$KERNEL_DIR/M"
else
  echo "Waarschuwing: geen M-binary gevonden in $BUNDLE_DIR/M. Zorg dat je M compileert en daar plaatst."
fi

cat << JSON > "$KERNEL_DIR/kernel.json"
{
  "argv": ["python3", "$KERNEL_DIR/m_kernel.py", "-f", "{connection_file}"],
  "display_name": "M",
  "language": "m",
  "interrupt_mode": "signal"
}
JSON

# 2. Installeer prebuilt JupyterLab syntax-highlighting extensie
EXT_DIR="$DATA_DIR/labextensions/jupyterlab-m-syntax"
if [ -d "$BUNDLE_DIR/labextension" ] && [ "$(ls -A "$BUNDLE_DIR/labextension")" ]; then
  rm -rf "$EXT_DIR"
  mkdir -p "$EXT_DIR"
  cp -R "$BUNDLE_DIR/labextension/"* "$EXT_DIR/"
fi

echo "M Jupyter kernel & syntax highlighting geinstalleerd in $DATA_DIR!"
