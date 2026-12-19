#!/usr/bin/env bash
set -e

BUNDLE_DIR="$HOME/m-jupyter-bundle"
mkdir -p "$BUNDLE_DIR/kernel" "$BUNDLE_DIR/labextension"

# MDH: changing references to the cM (source) directory to the Jupyter kernel folder
JUPYTER_KERNEL_DIR="$HOME/Library/Jupyter/kernels/m"

# 0. Kopieer install.sh en README_JUPYTER.md
cp "$JUPYTER_KERNEL_DIR/install.sh" "$BUNDLE_DIR/install.sh"
chmod +x "$BUNDLE_DIR/install.sh"
if [ -f "$JUPYTER_KERNEL_DIR/README_JUPYTER.md" ]; then
  cp "$JUPYTER_KERNEL_DIR/README_JUPYTER.md" "$BUNDLE_DIR/README.md"
fi

# 1. Kopieer de nieuwste gecompileerde M-binary
cp "$JUPYTER_KERNEL_DIR/M" "$BUNDLE_DIR/M"
chmod +x "$BUNDLE_DIR/M"

# 2. Kopieer de nieuwste m_kernel.py
cp "$JUPYTER_KERNEL_DIR/m_kernel.py" "$BUNDLE_DIR/kernel/m_kernel.py"

# 3. Ververs de prebuilt JupyterLab syntax-extensie en ruim build-logs op
if [ -d "$HOME/jupyterlab-m-syntax/jupyterlab_m_syntax/labextension" ]; then
  rm -rf "$BUNDLE_DIR/labextension/"*
  cp -R "$HOME/jupyterlab-m-syntax/jupyterlab_m_syntax/labextension/"* "$BUNDLE_DIR/labextension/"
  rm -f "$BUNDLE_DIR/labextension/build_log.json"
fi

# 4. Controleer tekstbestanden op harde paden (sla binary M over met -I)
if grep -rnI --exclude="*.map" "marcdehoogh" "$BUNDLE_DIR"; then
  echo "WAARSCHUWING: Er staan nog harde paden in de tekstbestanden van $BUNDLE_DIR!"
  exit 1
fi

# 5. Maak een schoon distributie-archief (zonder macOS AppleDouble bestanden)
COPYFILE_DISABLE=1 tar -czf "$HOME/m-jupyter-bundle.tar.gz" -C "$HOME" "m-jupyter-bundle"

echo "Klaar! Distributiepakket staat op: $HOME/m-jupyter-bundle.tar.gz"
