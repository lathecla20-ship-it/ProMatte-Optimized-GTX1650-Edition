# Registro de Cambios — PROMATTE OPTIMIZED – GTX 1650 EDITION

Base oficial: [`scornik/ProMatte`](https://github.com/scornik/ProMatte) `v1.0.3` (commit `aa375cd`, licencia GPL-2.0-or-later).

## Optimizaciones Implementadas

### 1. Preprocesamiento CPU Fusionado (`src/preprocessing/preprocess.h`, `src/preprocessing/preprocess.cpp`, `src/inference/inference_worker.cpp`)
- Nueva función `bgraToTensorAndLuma()` que convierte el frame BGRA8 a tensor `float` (NCHW/NHWC, RGB/BGR) **y** luma BT.601 en una sola pasada de memoria (reduce lecturas de RAM/L1 a la mitad).

### 2. Refinamiento CPU de Máscara sin Asignaciones por Fotograma (`src/postprocessing/matte_refine.h`, `src/postprocessing/matte_refine.cpp`)
- `MatteRefiner::filterComponents()`: reutilización de vectores scratch (`compAreas_`, `compTouchesBorder_`, `compSign_`, `compFlip_`) eliminando 4 asignaciones de heap por fotograma.
- Eliminación de divisiones/módulos enteros (`i % w`, `i / w`) dentro del bucle interno de flood-fill mediante empaquetado de coordenadas `(y << 16) | x`.
- `MatteRefiner::morphShift()`: separación de rutas sin ramas para píxeles interiores.
- **Resultado medido (A/B)**: reducción de **-31.7% a -36.5%** en tiempo de `MatteRefiner::process()`.

### 3. Estabilización Temporal O(1) + Guardia Anti-Pérdida de Detección (`src/temporal/temporal_stabilizer.h`, `src/temporal/temporal_stabilizer.cpp`)
- Reemplazo del filtro box 5×5 ingenuo por filtro separable con ventana deslizante O(1) y acceso row-major L1-friendly.
- Reemplazo de ~200.000 llamadas por fotograma a `std::pow(1 - k, frames)` (cuando AI FPS < 30) por una tabla LUT de 256 entradas precalculada una sola vez por fotograma.
- **Guardia anti-dropout (`dropoutGuard`)**: si la silueta válida colapsa abruptamente en 1 fotograma por parpadeo de luz o movimiento brusco, conserva suavemente la última máscara válida hasta `maxDropoutHoldFrames` (6 fotogramas) evitando destellos o pérdida momentánea de partes del cuerpo.
- **Resultado medido (A/B)**: aceleración de **4.0×** a 20 FPS (`10.425 ms → 2.564 ms` en Balanced 640×352; `21.347 ms → 5.355 ms` en Quality 896×512).

### 4. Backend ONNX Runtime + DirectML para i5-9400F (`src/backends/onnxruntime_backend.cpp`)
- `session.intra_op.allow_spinning = "0"` y `SetInterOpNumThreads(1)` explícito para evitar busy-spinning de hilos ORT y preservar núcleos libres del Intel Core i5-9400F (6C/6T) para OBS y codificación.
- Se mantiene DirectML (DML1 + `IoBinding` residente en GPU para RVM) y fallback automático DirectML → CPU sin forzar CUDA/TensorRT.

### 5. Pipeline GPU y Shader HLSL JBU con Fast-Path Early-Out (`data/effects/promatte_refine.effect`, `src/rendering/gpu_pipeline.h`, `src/rendering/gpu_pipeline.cpp`)
- **Early-out en `promatte_refine.effect`**: los píxeles de fondo puro (`alpha <= 0.004`) y persona pura (`alpha >= 0.996`) omiten el bucle bilateral de 16 taps + `exp()` (~70–80% de los píxeles en 1080p), conservando el 100% de JBU 4×4 en bordes, cabello y contornos.
- **Cache de uniformes `gs_eparam_t*`**: eliminación de ~40 búsquedas por nombre de uniformes HLSL en cada fotograma.
- **Asignación diferida (lazy) de render targets**: `featherRender_[0..1]` y niveles superiores de la pirámide Dual Kawase (`blurDown_`/`blurUp_`) solo se crean si realmente se utilizan, ahorrando ~16–24 MB de VRAM en tarjetas de 4 GB.

### 6. Controlador de Calidad Adaptativo con Protección de VRAM 4 GB (`src/performance/performance_controller.h`, `src/performance/performance_controller.cpp`, `src/obs/filter.cpp`)
- Telemetría liviana a 1 Hz de VRAM y RAM del proceso (sin procesos externos).
- Protección automática para GPUs ≤ 4.5 GB (GTX 1650): si el proceso supera el 50% de la VRAM dedicada de forma sostenida, reduce gradualmente el nivel de resolución IA con histéresis para evitar paginación WDDM.

### 7. Interfaz `PROMATTE PERFORMANCE OPTIMIZER` y Preset GTX 1650 (`src/ui/properties.cpp`, `src/obs/presets.cpp`, `src/obs/settings.cpp`, `data/locale/en-US.ini`)
- Nueva sección **`PROMATTE PERFORMANCE OPTIMIZER`** con perfil de rendimiento (`Auto` / `Performance` / `Balanced` / `Quality` / `Ultra`), modelo, backend, resolución de inferencia, frecuencia de inferencia (FPS), monitor de rendimiento en vivo (FPS cámara, FPS IA, inferencia ms, render ms, VRAM/RAM, resolución, modelo, perfil, fotogramas descartados) y botón **Restore GTX 1650 Defaults**.
- Nuevo preset **`GTX 1650 – Depth of Field (Optimized)`** activado por defecto en nuevas instancias (100% compatible con escenas previas y conservando todos los modos y presets originales).

### 8. Instalador Seguro y Script de Restauración (`installer/Install-ProMatte-GTX1650.ps1`, `installer/Restore-ProMatte-Backup.ps1`)
- Detección automática de versión de OBS Studio (`30–32` vs `33+`), cierre controlado de OBS, respaldo completo con manifiesto SHA-256, deduplicación de copias antiguas y restauración en 1 paso sin tocar modelos ni configuraciones del usuario.
