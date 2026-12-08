<?php

// Writes one light reading into sensor.html. Requires the same API key as
// post-sensor.php. The value written into the HTML is escaped.

function load_sensor_config() {
    $candidates = [
        dirname(__DIR__) . '/config/config.php',
        __DIR__ . '/config/config.php',
        __DIR__ . '/config.php',
    ];
    foreach ($candidates as $path) {
        if (!is_readable($path)) {
            continue;
        }
        $config = require $path;
        if (is_array($config)) {
            return $config;
        }
    }
    return null;
}

if (($_SERVER['REQUEST_METHOD'] ?? '') !== 'POST') {
    header('Allow: POST');
    http_response_code(405);
    echo 'Method not allowed.';
    exit;
}

$config = load_sensor_config();
if ($config === null) {
    http_response_code(500);
    echo 'Server configuration missing.';
    exit;
}

$api_key_value = (string)($config['api_key'] ?? '');
$api_key = $_POST['api_key'] ?? '';
if (!is_string($api_key) || $api_key_value === '' || !hash_equals($api_key_value, $api_key)) {
    http_response_code(401);
    echo 'Wrong API Key provided.';
    exit;
}

if (!isset($_POST['light']) || is_array($_POST['light'])) {
    http_response_code(400);
    echo 'Invalid light value.';
    exit;
}

$raw = trim((string)$_POST['light']);
if ($raw === '' || strlen($raw) > 32 || !is_numeric($raw)) {
    http_response_code(400);
    echo 'Invalid light value.';
    exit;
}

$light = (float)$raw;
// Same span as the ESP8266 ADC reading this sketch was written around.
if (!is_finite($light) || $light < 0.0 || $light > 1024.0) {
    http_response_code(400);
    echo 'Invalid light value.';
    exit;
}

$lightText = rtrim(rtrim(number_format($light, 4, '.', ''), '0'), '.');
if ($lightText === '' || $lightText === '-') {
    $lightText = '0';
}
$lightText = htmlspecialchars($lightText, ENT_QUOTES, 'UTF-8');

$write = '<p>Light Level: ' . $lightText . ' %</p>';
if (file_put_contents('sensor.html', $write) === false) {
    http_response_code(500);
    echo 'Write failed.';
    exit;
}
