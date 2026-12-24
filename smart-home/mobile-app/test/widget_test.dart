import 'package:flutter/material.dart';
import 'package:flutter_test/flutter_test.dart';
import 'package:provider/provider.dart';

import 'package:smart_home_ble/main.dart';
import 'package:smart_home_ble/models/appliance.dart';
import 'package:smart_home_ble/services/ble_service.dart';

void main() {
  testWidgets('Connection screen renders and enters Demo Mode dashboard',
      (WidgetTester tester) async {
    await tester.pumpWidget(
      ChangeNotifierProvider(
        create: (_) => BleService(),
        child: const SmartHomeApp(),
      ),
    );

    expect(find.byType(SmartHomeApp), findsOneWidget);
    expect(find.text('Connect to Device'), findsOneWidget);
    expect(find.text('Preview Dashboard (Demo Mode)'), findsOneWidget);

    await tester.tap(find.text('Preview Dashboard (Demo Mode)'));
    await tester.pump();
    await tester.pump(const Duration(milliseconds: 600));

    expect(find.text('DEMO'), findsOneWidget);
    expect(find.text('2 of 4 Active'), findsOneWidget);
    expect(find.text('Est. Load: 1300 / 5000 mA'), findsOneWidget);
    expect(find.text('Light'), findsOneWidget);
    expect(find.text('Fan'), findsOneWidget);
  });

  testWidgets('Emergency Stop requires confirmation and shuts off all devices',
      (WidgetTester tester) async {
    final ble = BleService()..enterDemoMode();
    addTearDown(ble.dispose);

    await tester.pumpWidget(
      ChangeNotifierProvider<BleService>.value(
        value: ble,
        child: const SmartHomeApp(),
      ),
    );
    await tester.pump();

    await tester.scrollUntilVisible(
      find.text('EMERGENCY STOP'),
      200,
      scrollable: find.byType(Scrollable).first,
    );
    await tester.tap(find.text('EMERGENCY STOP'));
    await tester.pump();
    await tester.pump(const Duration(milliseconds: 300));

    expect(find.text('Trigger Emergency Stop?'), findsOneWidget);
    await tester.tap(find.text('Shut Off All'));
    await tester.pump();
    await tester.pump(const Duration(milliseconds: 400));

    expect(ble.activeCount, 0);
    expect(ble.emergencyActive, isTrue);
    expect(ble.safetyAlert, isNotNull);

    await tester.pumpWidget(const SizedBox.shrink());
  });

  testWidgets('Collapsible BLE Console expands and shows quick commands',
      (WidgetTester tester) async {
    final ble = BleService()..enterDemoMode();
    addTearDown(ble.dispose);

    await tester.pumpWidget(
      ChangeNotifierProvider<BleService>.value(
        value: ble,
        child: const SmartHomeApp(),
      ),
    );
    await tester.pump();

    await tester.scrollUntilVisible(
      find.text('BLE CONSOLE'),
      200,
      scrollable: find.byType(Scrollable).first,
    );
    expect(find.text('STATUS'), findsNothing);

    await tester.tap(find.text('BLE CONSOLE'));
    await tester.pump();
    await tester.pump(const Duration(milliseconds: 350));

    await tester.ensureVisible(find.text('STATUS'));
    await tester.pump();
    expect(find.text('STATUS'), findsOneWidget);
    expect(find.text('HELP'), findsOneWidget);

    await tester.tap(find.text('STATUS'));
    await tester.pump();
    expect(ble.logEntries.any((e) => e.message.contains('→ STATUS')), isTrue);

    await tester.pumpWidget(const SizedBox.shrink());
  });

  group('BleService response parsing & telemetry', () {
    test('parses appliance ON/OFF, intensity, and computes estimated load', () {
      final ble = BleService();
      addTearDown(ble.dispose);

      ble.processIncomingLine('Appliance 1: ON (100%)');
      ble.processIncomingLine('Appliance 2: ON (45%)');

      expect(ble.activeCount, 2);
      expect(ble.estimatedCurrentMa, 1300); // 500 + 800 mA
      expect(ble.lastSyncTime, isNotNull);

      ble.processIncomingLine('Appliance 1: OFF (0%)');
      expect(ble.activeCount, 1);
      expect(ble.estimatedCurrentMa, 800);
    });

    test('captures safety/emergency banners and error lines', () {
      final ble = BleService();
      addTearDown(ble.dispose);

      ble.processIncomingLine('ERROR: Command rejected by safety manager');
      expect(ble.lastError, 'ERROR: Command rejected by safety manager');
      expect(ble.safetyAlert, 'ERROR: Command rejected by safety manager');

      ble.processIncomingLine('EMERGENCY STOP ACTIVATED');
      expect(ble.emergencyActive, isTrue);

      ble.dismissSafetyAlert();
      expect(ble.safetyAlert, isNull);
      expect(ble.emergencyActive, isFalse);

      ble.clearError();
      expect(ble.lastError, isNull);
    });

    test('ignores out-of-range appliance IDs safely', () {
      final ble = BleService();
      addTearDown(ble.dispose);

      ble.processIncomingLine('Appliance 9: ON (100%)');
      expect(ble.appliances.every((a) => !a.isOn), isTrue);
    });

    test('parses authoritative LOAD telemetry and ALERT_CLEAR responses', () {
      final ble = BleService();
      addTearDown(ble.dispose);

      ble.processIncomingLine('LOAD:1840,5000,SENSOR');
      expect(ble.estimatedCurrentMa, 1840);
      expect(ble.effectiveMaxCurrentMa, 5000);
      expect(ble.loadSource, 'SENSOR');

      ble.processIncomingLine('EMERGENCY STOP ACTIVATED');
      expect(ble.emergencyActive, isTrue);

      ble.processIncomingLine('ALERT_CLEAR: Emergency lock cleared');
      expect(ble.emergencyActive, isFalse);
      expect(ble.safetyAlert, isNull);
    });
  });

  test('Scene presets match expected 4 appliances', () {
    expect(Scene.presets.length, 4);
    expect(Scene.presets[0].states, {1: 0, 2: 0, 3: 0, 4: 0});
    expect(Scene.presets[1].states, {1: 100, 2: 100, 3: 0, 4: 0});
    expect(Scene.presets[2].states, {1: 30, 2: 20, 3: 0, 4: 0});
    expect(Scene.presets[3].states, {1: 100, 2: 100, 3: 100, 4: 100});
  });
}
