import 'package:flutter/material.dart';

import '../theme/app_theme.dart';
import '../models/appliance.dart';

/// Glassmorphic scene-preset button with crisp vector iconography and active glow.
class SceneButton extends StatelessWidget {
  final Scene scene;
  final bool isActive;
  final VoidCallback onPressed;

  const SceneButton({
    super.key,
    required this.scene,
    required this.isActive,
    required this.onPressed,
  });

  IconData get _icon {
    switch (scene.id) {
      case 1:
        return Icons.nights_stay_rounded;
      case 2:
        return Icons.home_rounded;
      case 3:
        return Icons.bedtime_rounded;
      case 4:
        return Icons.auto_awesome_rounded;
      default:
        return Icons.tune_rounded;
    }
  }

  String get _hint {
    switch (scene.id) {
      case 1:
        return 'All Off';
      case 2:
        return 'Light+Fan';
      case 3:
        return 'Dim 30%';
      case 4:
        return 'Full On';
      default:
        return '';
    }
  }

  @override
  Widget build(BuildContext context) {
    return Material(
      color: Colors.transparent,
      borderRadius: BorderRadius.circular(16),
      child: InkWell(
        onTap: onPressed,
        borderRadius: BorderRadius.circular(16),
        splashColor: AppTheme.accentBlue.withValues(alpha: 0.16),
        child: AnimatedContainer(
          duration: const Duration(milliseconds: 250),
          curve: Curves.easeOutCubic,
          padding: const EdgeInsets.symmetric(vertical: 12, horizontal: 4),
          decoration: BoxDecoration(
            borderRadius: BorderRadius.circular(16),
            color: isActive
                ? AppTheme.accentBlue.withValues(alpha: 0.16)
                : AppTheme.bgCard,
            border: Border.all(
              color: isActive
                  ? AppTheme.accentBlue.withValues(alpha: 0.55)
                  : AppTheme.borderGlass,
              width: isActive ? 1.3 : 1,
            ),
            boxShadow: isActive
                ? [
                    BoxShadow(
                      color: AppTheme.accentBlue.withValues(alpha: 0.18),
                      blurRadius: 16,
                      offset: const Offset(0, 4),
                    ),
                  ]
                : null,
          ),
          child: Column(
            mainAxisSize: MainAxisSize.min,
            children: [
              Icon(
                _icon,
                size: 21,
                color: isActive ? AppTheme.accentCyan : AppTheme.textSecondary,
              ),
              const SizedBox(height: 6),
              Text(
                scene.name,
                maxLines: 1,
                overflow: TextOverflow.ellipsis,
                style: TextStyle(
                  fontSize: 12,
                  fontWeight: FontWeight.w700,
                  color: isActive ? AppTheme.textPrimary : AppTheme.textSecondary,
                ),
              ),
              if (_hint.isNotEmpty) ...[
                const SizedBox(height: 2),
                Text(
                  _hint,
                  maxLines: 1,
                  overflow: TextOverflow.ellipsis,
                  style: TextStyle(
                    fontSize: 9.5,
                    fontWeight: FontWeight.w500,
                    color: isActive ? AppTheme.accentCyan : AppTheme.textMuted,
                  ),
                ),
              ],
            ],
          ),
        ),
      ),
    );
  }
}
