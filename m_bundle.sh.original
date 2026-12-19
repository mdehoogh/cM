#!/usr/bin/env bash
set -e

mkdir -p ~/m-jupyter-bundle/kernel

# MDH: assuming all relevant files are present in the Jupyter kernel path so we won't need to use the cM folder directly

# 0. Kopieer install.sh naar de bundle directory
cp ~/Library/Jupyter/kernels/m/install.sh ~/m-jupyter-bundle/install.sh
chmod +x ~/m-jupyter-bundle/install.sh

# 1. Kopieer de nieuwste gecompileerde M-binary (aannemende dat M in de kernel staat)
cp ~/Library/Jupyter/kernels/m/M ~/m-jupyter-bundle/M
chmod +x ~/m-jupyter-bundle/M

# 2. Kopieer de nieuwste m_kernel.py
cp ~/Library/Jupyter/kernels/m/m_kernel.py ~/m-jupyter-bundle/kernel/m_kernel.py

# 3. Ververs de prebuilt JupyterLab syntax-extensie (indien aanwezig)
if [ -d ~/jupyterlab-m-syntax/jupyterlab_m_syntax/labextension ]; then
	mkdir -p ~/m-jupyter-bundle/labextension
  rm -rf ~/m-jupyter-bundle/labextension/*
  cp -R ~/jupyterlab-m-syntax/jupyterlab_m_syntax/labextension/* ~/m-jupyter-bundle/labextension/
fi

# 4. Controleer of er geen harde paden zijn achtergebleven
grep -rn "marcdehoogh" ~/m-jupyter-bundle || echo "Bundel klaar en 100% draagbaar!"
