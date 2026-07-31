from __future__ import annotations

import math
import time
from dataclasses import dataclass, field


@dataclass(slots=True)
class LegacyAnalysis:
    """Exact computation from the former NodeState.update_congestion().

    It deliberately has no network side effect. A prolonged static-baseline
    condition is exposed to orchestration, which may issue authenticated control
    only after an authorized policy decision.
    """
    base_std: float = 1.0
    base_delta: float = 1.0
    base_sad: float = 100.0
    var_sad: float = 1.0
    static_block_time: float = 0.0
    last_update: float = field(default_factory=time.monotonic)
    congestion_pct: float = 0.0

    def update(self, delta_ratio: float, std_dev: float, sad_value: float,
               now: float | None = None) -> tuple[float, float, float, bool]:
        current_time = time.monotonic() if now is None else now
        dt = max(0.0, current_time - self.last_update)
        self.last_update = current_time
        self.base_std = (0.8 * self.base_std + 0.2 * std_dev if std_dev < self.base_std
                         else 0.999 * self.base_std + 0.001 * std_dev)
        if sad_value < self.base_sad:
            self.base_sad = 0.8 * self.base_sad + 0.2 * sad_value
            diff = sad_value - self.base_sad
            self.var_sad = 0.8 * self.var_sad + 0.2 * diff * diff
        else:
            self.base_sad = 0.999 * self.base_sad + 0.001 * sad_value
            diff = sad_value - self.base_sad
            self.var_sad = 0.999 * self.var_sad + 0.001 * diff * diff
        self.var_sad = max(0.0001, self.var_sad)
        std_sad = math.sqrt(self.var_sad)
        is_biological = sad_value - self.base_sad > 3.0 * std_sad
        self.base_delta = (0.8 * self.base_delta + 0.2 * delta_ratio if delta_ratio < self.base_delta
                           else 0.999 * self.base_delta + 0.001 * delta_ratio)
        self.base_delta = max(0.01, self.base_delta)
        static_baseline = False
        if delta_ratio > self.base_delta * 3.0 and not is_biological:
            self.static_block_time += dt
            if self.static_block_time > 10.0:
                static_baseline = True
                self.static_block_time = 0.0
                self.base_std, self.base_delta, self.var_sad = 1.0, 1.0, 1.0
        else:
            self.static_block_time = 0.0
        if is_biological:
            self.congestion_pct = ((delta_ratio - self.base_delta) / (1.0 - self.base_delta)) * 100.0
        else:
            self.congestion_pct = 0.0
        self.congestion_pct = max(0.0, min(100.0, self.congestion_pct))
        z_score = (sad_value - self.base_sad) / std_sad
        return self.congestion_pct, z_score, self.base_std, static_baseline
