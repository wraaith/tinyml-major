import 'package:flutter/material.dart';
import 'package:flutter/services.dart';

import '../theme/app_theme.dart';
import '../models/appliance.dart';

/// Glassmorphism appliance card with smooth local slider preview,
/// BLE-debounced intensity commit on release, and speed-aware fan animation.
class ApplianceCard extends StatefulWidget {
  final Appliance appliance;
  final Color accentColor;
  final VoidCallback onToggle;
  final ValueChanged<int> onIntensityChanged;

  const ApplianceCard({
    super.key,
    required this.appliance,
    required this.accentColor,
    required this.onToggle,
    required this.onIntensityChanged,
  });

  @override
  State<ApplianceCard> createState() => _ApplianceCardState();
}

class _ApplianceCardState extends State<ApplianceCard> {
  int? _draggingIntensity;

  @override
  void didUpdateWidget(covariant ApplianceCard oldWidget) {
    super.didUpdateWidget(oldWidget);
    if (oldWidget.appliance.intensity != widget.appliance.intensity ||
        oldWidget.appliance.isOn != widget.appliance.isOn) {
      _draggingIntensity = null;
    }
  }

  int get _displayIntensity => _draggingIntensity ?? widget.appliance.intensity;
  bool get _displayIsOn => _draggingIntensity != null
      ? _draggingIntensity! > 0
      : widget.appliance.isOn;

  IconData _icon(bool isOn) {
    switch (widget.appliance.icon) {
      case 'light':
        return isOn ? Icons.lightbulb_rounded : Icons.lightbulb_outline_rounded;
      case 'fan':
        return Icons.air_rounded;
      case 'heater':
        return Icons.local_fire_department_rounded;
      case 'pump':
        return isOn ? Icons.water_drop_rounded : Icons.water_drop_outlined;
      default:
        return Icons.power_settings_new_rounded;
    }
  }

  String get _dimLabel {
    switch (widget.appliance.icon) {
      case 'light':
        return 'BRIGHTNESS';
      case 'fan':
        return 'SPEED';
      case 'heater':
        return 'POWER';
      case 'pump':
        return 'FLOW';
      default:
        return 'LEVEL';
    }
  }

  @override
  Widget build(BuildContext context) {
    final isOn = _displayIsOn;
    final intensity = _displayIntensity;
    final accent = widget.accentColor;

    return AnimatedContainer(
      duration: const Duration(milliseconds: 300),
      curve: Curves.easeOutCubic,
      decoration: BoxDecoration(
        color: isOn ? AppTheme.bgCardElevated : AppTheme.bgCard,
        borderRadius: BorderRadius.circular(20),
        border: Border.all(
          color: isOn ? accent.withValues(alpha: 0.38) : AppTheme.borderGlass,
          width: 1,
        ),
        boxShadow: [
          BoxShadow(
            color: Colors.black.withValues(alpha: 0.25),
            blurRadius: 18,
            offset: const Offset(0, 4),
          ),
          if (isOn)
            BoxShadow(
              color: accent.withValues(alpha: 0.16 * (intensity / 100.0).clamp(0.35, 1.0)),
              blurRadius: 26,
              offset: const Offset(0, 4),
            ),
        ],
      ),
      child: Stack(
        children: [
          // Inner radial glow scaled subtly by current intensity
          if (isOn)
            Positioned.fill(
              child: DecoratedBox(
                decoration: BoxDecoration(
                  borderRadius: BorderRadius.circular(20),
                  gradient: RadialGradient(
                    center: const Alignment(-0.55, -0.65),
                    radius: 1.25,
                    colors: [
                      accent.withValues(alpha: 0.10 * (intensity / 100.0).clamp(0.3, 1.0)),
                      Colors.transparent,
                    ],
                  ),
                ),
              ),
            ),

          Padding(
            padding: const EdgeInsets.fromLTRB(14, 14, 14, 10),
            child: Column(
              crossAxisAlignment: CrossAxisAlignment.start,
              children: [
                // Top Row: Appliance Icon (left) + Power Toggle Button (right)
                Row(
                  mainAxisAlignment: MainAxisAlignment.spaceBetween,
                  children: [
                    AnimatedContainer(
                      duration: const Duration(milliseconds: 280),
                      width: 44,
                      height: 44,
                      decoration: BoxDecoration(
                        borderRadius: BorderRadius.circular(13),
                        color: isOn
                            ? accent.withValues(alpha: 0.15)
                            : AppTheme.bgGlass,
                        border: Border.all(
                          color: isOn
                              ? accent.withValues(alpha: 0.30)
                              : AppTheme.borderGlass,
                        ),
                      ),
                      child: _buildIcon(isOn, intensity),
                    ),
                    Material(
                      color: Colors.transparent,
                      shape: const CircleBorder(),
                      child: InkWell(
                        onTap: widget.onToggle,
                        customBorder: const CircleBorder(),
                        splashColor: accent.withValues(alpha: 0.22),
                        child: AnimatedContainer(
                          duration: const Duration(milliseconds: 280),
                          width: 42,
                          height: 42,
                          decoration: BoxDecoration(
                            shape: BoxShape.circle,
                            color: isOn
                                ? accent.withValues(alpha: 0.18)
                                : AppTheme.bgGlass,
                            border: Border.all(
                              color: isOn
                                  ? accent.withValues(alpha: 0.48)
                                  : AppTheme.borderGlass,
                              width: isOn ? 1.5 : 1,
                            ),
                            boxShadow: isOn
                                ? [
                                    BoxShadow(
                                      color: accent.withValues(alpha: 0.28),
                                      blurRadius: 12,
                                    ),
                                  ]
                                : null,
                          ),
                          child: Icon(
                            Icons.power_settings_new_rounded,
                            size: 20,
                            color: isOn ? accent : AppTheme.textMuted,
                          ),
                        ),
                      ),
                    ),
                  ],
                ),
                const SizedBox(height: 12),

                // Name + live ON/OFF badge
                Row(
                  mainAxisAlignment: MainAxisAlignment.spaceBetween,
                  children: [
                    Flexible(
                      child: Text(
                        widget.appliance.name,
                        overflow: TextOverflow.ellipsis,
                        style: const TextStyle(
                          fontSize: 16,
                          fontWeight: FontWeight.w700,
                          color: AppTheme.textPrimary,
                        ),
                      ),
                    ),
                    const SizedBox(width: 6),
                    AnimatedContainer(
                      duration: const Duration(milliseconds: 250),
                      padding: const EdgeInsets.symmetric(
                        horizontal: 8,
                        vertical: 3,
                      ),
                      decoration: BoxDecoration(
                        borderRadius: BorderRadius.circular(100),
                        color: isOn
                            ? AppTheme.accentGreen.withValues(alpha: 0.16)
                            : AppTheme.bgGlass,
                      ),
                      child: Text(
                        isOn ? 'ON' : 'OFF',
                        style: TextStyle(
                          fontSize: 10,
                          fontWeight: FontWeight.w700,
                          letterSpacing: 0.8,
                          color: isOn
                              ? AppTheme.accentGreen
                              : AppTheme.textMuted,
                        ),
                      ),
                    ),
                  ],
                ),
                const Spacer(),

                // Label + percentage readout row
                Row(
                  mainAxisAlignment: MainAxisAlignment.spaceBetween,
                  children: [
                    Text(
                      _dimLabel,
                      style: const TextStyle(
                        fontSize: 9.5,
                        fontWeight: FontWeight.w600,
                        letterSpacing: 0.7,
                        color: AppTheme.textMuted,
                      ),
                    ),
                    Text(
                      '$intensity%',
                      style: TextStyle(
                        fontSize: 12,
                        fontWeight: FontWeight.w700,
                        color: isOn ? accent : AppTheme.textSecondary,
                      ),
                    ),
                  ],
                ),
                const SizedBox(height: 2),

                // Slider — local preview during drag, commits BLE command on release
                SliderTheme(
                  data: SliderTheme.of(context).copyWith(
                    activeTrackColor: isOn ? accent : AppTheme.textMuted,
                    thumbColor: isOn ? accent : AppTheme.textSecondary,
                    overlayColor: accent.withValues(alpha: 0.14),
                    inactiveTrackColor: AppTheme.borderGlass,
                    trackHeight: 4,
                    thumbShape: const RoundSliderThumbShape(
                      enabledThumbRadius: 7,
                    ),
                    overlayShape: const RoundSliderOverlayShape(
                      overlayRadius: 14,
                    ),
                  ),
                  child: Slider(
                    value: intensity.toDouble().clamp(0, 100),
                    min: 0,
                    max: 100,
                    divisions: 20,
                    onChanged: (v) {
                      final rounded = v.round();
                      if (_draggingIntensity != rounded) {
                        HapticFeedback.selectionClick();
                        setState(() => _draggingIntensity = rounded);
                      }
                    },
                    onChangeEnd: (v) {
                      final finalVal = v.round();
                      setState(() => _draggingIntensity = null);
                      widget.onIntensityChanged(finalVal);
                    },
                  ),
                ),
              ],
            ),
          ),
        ],
      ),
    );
  }

  Widget _buildIcon(bool isOn, int intensity) {
    final iconData = _icon(isOn);
    if (widget.appliance.icon == 'fan' && isOn) {
      return _SpinningIcon(
        icon: iconData,
        color: widget.accentColor,
        intensity: intensity,
      );
    }
    return Icon(
      iconData,
      size: 24,
      color: isOn ? widget.accentColor : AppTheme.textSecondary,
    );
  }
}

/// Continuously spinning fan icon whose rotation speed scales with intensity.
class _SpinningIcon extends StatefulWidget {
  final IconData icon;
  final Color color;
  final int intensity;

  const _SpinningIcon({
    required this.icon,
    required this.color,
    required this.intensity,
  });

  @override
  State<_SpinningIcon> createState() => _SpinningIconState();
}

class _SpinningIconState extends State<_SpinningIcon>
    with SingleTickerProviderStateMixin {
  late final AnimationController _ctrl;

  Duration _durationForIntensity(int intensity) {
    // 100% -> 550 ms fast spin, 5% -> 1800 ms gentle spin
    final clamped = intensity.clamp(5, 100);
    final ms = (1850 - (clamped * 13)).clamp(550, 1800);
    return Duration(milliseconds: ms);
  }

  @override
  void initState() {
    super.initState();
    _ctrl = AnimationController(
      vsync: this,
      duration: _durationForIntensity(widget.intensity),
    )..repeat();
  }

  @override
  void didUpdateWidget(covariant _SpinningIcon oldWidget) {
    super.didUpdateWidget(oldWidget);
    if (oldWidget.intensity != widget.intensity) {
      _ctrl.duration = _durationForIntensity(widget.intensity);
      if (_ctrl.isAnimating) {
        _ctrl.repeat();
      }
    }
  }

  @override
  void dispose() {
    _ctrl.dispose();
    super.dispose();
  }

  @override
  Widget build(BuildContext context) {
    return RotationTransition(
      turns: _ctrl,
      child: Icon(widget.icon, size: 24, color: widget.color),
    );
  }
}
