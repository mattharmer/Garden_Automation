<?php

// Duplicate of public_html/post-sensor.php, kept so older copies of the tree
// still have the script. The live server file is public_html/post-sensor.php
// (the site document root). This root copy is safe to remove later.
// Same prepared-statement insert, so it is not an open SQL path if it is hit.

$configFile = __DIR__ . '/config.php';
if (!is_readable($configFile)) {
    http_response_code(500);
    echo 'Server configuration missing.';
    exit;
}

$config = require $configFile;
if (!is_array($config)) {
    http_response_code(500);
    echo 'Server configuration missing.';
    exit;
}

$servername = (string)($config['servername'] ?? '');
$dbname = (string)($config['dbname'] ?? '');
$username = (string)($config['username'] ?? '');
$password = (string)($config['password'] ?? '');
$api_key_value = (string)($config['api_key'] ?? '');

if (($_SERVER['REQUEST_METHOD'] ?? '') !== 'POST') {
    echo 'No data posted with HTTP POST.';
    exit;
}

$api_key = $_POST['api_key'] ?? '';
if (!is_string($api_key) || $api_key_value === '' || !hash_equals($api_key_value, $api_key)) {
    echo 'Wrong API Key provided.';
    exit;
}

$fields = [
    'valueDHT11t',
    'valueDHT11h',
    'valueTZT',
    'valueCSMSV2',
    'valueDS18B20',
    'valueRELAY01',
];

$values = [];
foreach ($fields as $field) {
    if (!isset($_POST[$field]) || is_array($_POST[$field])) {
        http_response_code(400);
        echo 'Invalid ' . htmlspecialchars($field, ENT_QUOTES, 'UTF-8') . '.';
        exit;
    }
    $raw = trim((string)$_POST[$field]);
    if ($raw === '' || strlen($raw) > 32 || !is_numeric($raw) || !is_finite((float)$raw)) {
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
