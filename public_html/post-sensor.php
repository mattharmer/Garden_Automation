<?php

// Live sensor ingest. Credentials live outside the web root, in
// config/config.php (see config/config.example.php).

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

function reject_method_unless_post() {
    if (($_SERVER['REQUEST_METHOD'] ?? '') === 'POST') {
        return;
    }
    header('Allow: POST');
    http_response_code(405);
    echo 'Method not allowed.';
    exit;
}

function require_api_key($expected) {
    $api_key = $_POST['api_key'] ?? '';
    if (!is_string($api_key) || $expected === '' || !hash_equals($expected, $api_key)) {
        http_response_code(401);
        echo 'Wrong API Key provided.';
        exit;
    }
}

reject_method_unless_post();

$config = load_sensor_config();
if ($config === null) {
    http_response_code(500);
    echo 'Server configuration missing.';
    exit;
}

$servername = (string)($config['servername'] ?? '');
$dbname = (string)($config['dbname'] ?? '');
$username = (string)($config['username'] ?? '');
$password = (string)($config['password'] ?? '');
$api_key_value = (string)($config['api_key'] ?? '');

require_api_key($api_key_value);

// Ranges match the values the firmware posts: DHT and soil temperatures,
// humidity percent, shade minutes, mapped or raw moisture, relay minutes.
$ranges = [
    'valueDHT11t' => [-40.0, 85.0],
    'valueDHT11h' => [0.0, 100.0],
    'valueTZT' => [0.0, 60.0],
    'valueCSMSV2' => [0.0, 1024.0],
    'valueDS18B20' => [-40.0, 85.0],
    'valueRELAY01' => [0.0, 60.0],
];

$values = [];
foreach ($ranges as $field => $bounds) {
    if (!isset($_POST[$field]) || is_array($_POST[$field])) {
        http_response_code(400);
        echo 'Invalid ' . htmlspecialchars($field, ENT_QUOTES, 'UTF-8') . '.';
        exit;
    }
    $raw = trim((string)$_POST[$field]);
    if ($raw === '' || strlen($raw) > 32 || !is_numeric($raw)) {
        http_response_code(400);
        echo 'Invalid ' . htmlspecialchars($field, ENT_QUOTES, 'UTF-8') . '.';
        exit;
    }
    $number = (float)$raw;
    if (!is_finite($number) || $number < $bounds[0] || $number > $bounds[1]) {
        http_response_code(400);
        echo 'Invalid ' . htmlspecialchars($field, ENT_QUOTES, 'UTF-8') . '.';
        exit;
    }
    $values[$field] = $raw;
}

$valueDHT11t = $values['valueDHT11t'];
$valueDHT11h = $values['valueDHT11h'];
$valueTZT = $values['valueTZT'];
$valueCSMSV2 = $values['valueCSMSV2'];
$valueDS18B20 = $values['valueDS18B20'];
$valueRELAY01 = $values['valueRELAY01'];

// PHP 8+ throws on mysqli errors by default. Report them as a generic failure.
mysqli_report(MYSQLI_REPORT_OFF);

$conn = @new mysqli($servername, $username, $password, $dbname);
if ($conn->connect_error) {
    error_log('post-sensor connection failed');
    http_response_code(500);
    echo 'Connection failed.';
    exit;
}

$sql = 'INSERT INTO Sensor (valueDHT11t, valueDHT11h, valueTZT, valueCSMSV2, valueDS18B20, valueRELAY01) VALUES (?, ?, ?, ?, ?, ?)';
$stmt = $conn->prepare($sql);
if ($stmt === false) {
    error_log('post-sensor prepare failed');
    http_response_code(500);
    echo 'Insert failed.';
    $conn->close();
    exit;
}

$bound = $stmt->bind_param(
    'ssssss',
    $valueDHT11t,
    $valueDHT11h,
    $valueTZT,
    $valueCSMSV2,
    $valueDS18B20,
    $valueRELAY01
);
if ($bound === false || $stmt->execute() === false) {
    error_log('post-sensor insert failed');
    http_response_code(500);
    echo 'Insert failed.';
} else {
    echo 'New record created successfully';
}

$stmt->close();
$conn->close();
